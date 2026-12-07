#include "ImmutableAudienceSubsystem.h"

#include "Engine/GameInstance.h"
#include "GeneralProjectSettings.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "HAL/PlatformProperties.h"
#include "ImmutableAudienceCore/Audience.h"
#include "AttributionProviders.h"
#include "DeepLinkCapture.h"
#include "DeviceInfo.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/CoreMisc.h"
#include "Async/Async.h"
#include "ImmutableAudienceCore/Distribution.h"
#include "OnlineSubsystem.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "ImmutableAudienceSettings.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Stats/Stats.h"
#include "UnrealPorts.h"

DEFINE_LOG_CATEGORY_STATIC(LogImmutableAudience, Log, All);

using namespace ImmutableAudience;
namespace core = imtbl::audience;

struct UImmutableAudienceSubsystem::FImpl
{
	explicit FImpl(const FString& StoreSubDir) : Files(StoreSubDir) {}

	FUnrealClock Clock;
	FUnrealIdGenerator Ids;
	FUnrealFileStore Files;
	FUnrealHttpClient Http;
	std::unique_ptr<core::IAttributionProvider> Attribution;  // before Client: outlives it
	core::Client Client{core::Client::Deps{Clock, Ids, Files, Http}};
};

namespace
{
core::ConsentLevel ToCore(EImmutableConsentLevel L)
{
	switch (L)
	{
	case EImmutableConsentLevel::Anonymous: return core::ConsentLevel::kAnonymous;
	case EImmutableConsentLevel::Full: return core::ConsentLevel::kFull;
	default: return core::ConsentLevel::kNone;
	}
}

EImmutableConsentLevel FromCore(core::ConsentLevel L)
{
	switch (L)
	{
	case core::ConsentLevel::kAnonymous: return EImmutableConsentLevel::Anonymous;
	case core::ConsentLevel::kFull: return EImmutableConsentLevel::Full;
	default: return EImmutableConsentLevel::None;
	}
}

core::SkanCoarse ToCore(EImmutableSkanCoarseValue C)
{
	switch (C)
	{
	case EImmutableSkanCoarseValue::Low: return core::SkanCoarse::kLow;
	case EImmutableSkanCoarseValue::Medium: return core::SkanCoarse::kMedium;
	case EImmutableSkanCoarseValue::High: return core::SkanCoarse::kHigh;
	default: return core::SkanCoarse::kNone;
	}
}

core::IdentityType ToCore(EImmutableIdentityType T)
{
	switch (T)
	{
	case EImmutableIdentityType::Passport: return core::IdentityType::kPassport;
	case EImmutableIdentityType::Steam: return core::IdentityType::kSteam;
	case EImmutableIdentityType::Epic: return core::IdentityType::kEpic;
	case EImmutableIdentityType::Google: return core::IdentityType::kGoogle;
	case EImmutableIdentityType::Apple: return core::IdentityType::kApple;
	case EImmutableIdentityType::Discord: return core::IdentityType::kDiscord;
	case EImmutableIdentityType::Email: return core::IdentityType::kEmail;
	default: return core::IdentityType::kCustom;
	}
}

EImmutableAudienceErrorCode FromCore(core::ErrorCode C)
{
	switch (C)
	{
	case core::ErrorCode::kValidationRejected: return EImmutableAudienceErrorCode::ValidationRejected;
	case core::ErrorCode::kConsentSyncFailed: return EImmutableAudienceErrorCode::ConsentSyncFailed;
	case core::ErrorCode::kNetworkError: return EImmutableAudienceErrorCode::NetworkError;
	case core::ErrorCode::kConsentPersistFailed: return EImmutableAudienceErrorCode::ConsentPersistFailed;
	default: return EImmutableAudienceErrorCode::FlushFailed;
	}
}

core::Value StringMap(const TMap<FString, FString>& Map)
{
	core::Value Out = core::Value::MakeObject();
	for (const TPair<FString, FString>& Pair : Map)
	{
		Out.Set(ToStd(Pair.Key), ToStd(Pair.Value));
	}
	return Out;
}

bool Report(const core::Result& R, const TCHAR* What)
{
	if (!R.ok)
	{
		UE_LOG(LogImmutableAudience, Warning, TEXT("%s: %s"), What, *FromStd(R.message));
	}
	return R.ok;
}

FString PluginVersion()
{
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ImmutableAudience")))
	{
		return Plugin->GetDescriptor().VersionName;
	}
	return TEXT("0.0.0");
}
} // namespace

bool UImmutableAudienceSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}
	if (IsRunningDedicatedServer() || IsRunningCommandlet())
	{
		return false;
	}
	// GIsEditor is true in the editor and in PIE, false in a packaged game or a -game launch.
	if (GIsEditor && !GetDefault<UImmutableAudienceSettings>()->bEnableInEditor)
	{
		return false;
	}
	return true;
}

void UImmutableAudienceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Several PIE clients share one process and one Saved/ folder: give each its own files.
	FString StoreSubDir;
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const FWorldContext* Context = GameInstance->GetWorldContext())
		{
			if (Context->WorldType == EWorldType::PIE)
			{
				StoreSubDir = FString::Printf(TEXT("ImmutableAudiencePIE/%d"), Context->PIEInstance);
			}
		}
	}
	Impl = MakeShared<FImpl>(StoreSubDir);
	BindLifecycle();

	const UImmutableAudienceSettings* Settings = GetDefault<UImmutableAudienceSettings>();
	if (Settings->bAutoInit)
	{
		if (Settings->PublishableKey.IsEmpty())
		{
			UE_LOG(LogImmutableAudience, Log, TEXT("Auto Init is on but no Publishable Key is set (Project Settings > Plugins > Immutable Audience)."));
		}
		else
		{
			Init();
		}
	}
}

void UImmutableAudienceSubsystem::Deinitialize()
{
	StopDeepLinkCapture();
	UnbindLifecycle();
	if (Impl.IsValid())
	{
		// Persists queued events; they are sent on the next launch. Sending needs the
		// event loop, which is already stopping here.
		Impl->Client.Shutdown();
		Impl.Reset();
	}
	Super::Deinitialize();
}

void UImmutableAudienceSubsystem::Tick(float)
{
	if (Impl.IsValid())
	{
		Impl->Client.Tick();
	}
}

bool UImmutableAudienceSubsystem::IsTickable() const
{
	return Impl.IsValid() && Impl->Client.initialized();
}

TStatId UImmutableAudienceSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UImmutableAudienceSubsystem, STATGROUP_Tickables);
}

bool UImmutableAudienceSubsystem::Init()
{
	const UImmutableAudienceSettings* Settings = GetDefault<UImmutableAudienceSettings>();
	return StartClient(Settings->PublishableKey, Settings->DefaultConsent, /*bFromSettings*/ true);
}

bool UImmutableAudienceSubsystem::InitWithKey(const FString& PublishableKey, EImmutableConsentLevel Consent)
{
	return StartClient(PublishableKey, Consent, /*bFromSettings*/ false);
}

bool UImmutableAudienceSubsystem::StartClient(const FString& Key, EImmutableConsentLevel Consent, bool bFromSettings)
{
	if (!Impl.IsValid())
	{
		return false;
	}
	const UImmutableAudienceSettings* Settings = GetDefault<UImmutableAudienceSettings>();

	core::Config Config;
	Config.publishable_key = ToStd(Key);
	Config.consent = ToCore(Consent);
	Config.library_version = ToStd(PluginVersion());
	Config.distribution_platform = ToStd(Settings->DistributionPlatform);
	if (Config.distribution_platform.empty())
	{
		// Not set explicitly: detect Steam or the Epic launcher, as the Unity SDK does.
		std::vector<std::string> Args;
		TArray<FString> Parts;
		FString(FCommandLine::Get()).ParseIntoArray(Parts, TEXT(" "), true);
		for (const FString& Part : Parts)
		{
			Args.push_back(ToStd(Part));
		}
		const bool bSteam = IOnlineSubsystem::DoesInstanceExist(FName(TEXT("STEAM")));
		Config.distribution_platform = core::PickDistributionPlatform(bSteam, Args);
#if defined(PLATFORM_PS5) && PLATFORM_PS5
		Config.distribution_platform = "playstation";  // new wire value, pending backend confirmation
#elif (defined(PLATFORM_XSX) && PLATFORM_XSX) || (defined(PLATFORM_XBOXONE) && PLATFORM_XBOXONE)
		Config.distribution_platform = "xbox";  // new wire value, pending backend confirmation
#elif defined(PLATFORM_SWITCH) && PLATFORM_SWITCH
		Config.distribution_platform = "switch";  // new wire value, pending backend confirmation
#endif
	}
	Config.test_mode = Settings->bTestMode;
	Config.flush_interval_seconds = Settings->FlushIntervalSeconds;
	Config.flush_size = Settings->FlushSize;
	Config.base_url = ToStd(Settings->BaseUrl);
	Config.session_pause_timeout_seconds = Settings->SessionPauseTimeoutSeconds;
	Config.autocapture_first_launch = Settings->bTrackFirstLaunch;
	Config.autocapture_app_updated = Settings->bTrackAppUpdated;
	if (Settings->bEnableMobileAttribution)
	{
		Impl->Attribution = MakePlatformAttribution();  // null where the platform has none
		Config.enable_mobile_attribution = Impl->Attribution != nullptr;
		Config.attribution = Impl->Attribution.get();
		Config.att_wait_seconds = Settings->AttWaitSeconds;
	}

	for (const FString& Name : Settings->BlockedEvents)
	{
		Config.blocked_events.push_back(ToStd(Name));
	}
	for (const FImmutableSkanRule& R : Settings->SkanRules)
	{
		Config.skan_rules.push_back({ToStd(R.EventName), R.FineValue, ToCore(R.CoarseValue), R.bLockWindow, R.MinValue});
	}
	Config.fetch_remote_config = Settings->bFetchRemoteConfig;

	// Mirrors the Unity SDK's launch properties and message context. PENDING BACKEND CONFIRMATION: "engine_version".
	Config.launch_properties.Set("version", ToStd(GetDefault<UGeneralProjectSettings>()->ProjectVersion));
	CollectDeviceContext(Config.context, Config.launch_properties);
	for (const TPair<FString, FString>& Override : Settings->ContextOverrides)
	{
		Config.context.Set(ToStd(Override.Key), ToStd(Override.Value));
	}

	TWeakObjectPtr<UImmutableAudienceSubsystem> Weak(this);
	Config.on_error = [Weak](const core::AudienceError& E)
	{
		if (UImmutableAudienceSubsystem* Self = Weak.Get())
		{
			UE_LOG(LogImmutableAudience, Warning, TEXT("%s"), *FromStd(E.message));
			Self->OnError.Broadcast(FromCore(E.code), FromStd(E.message));
		}
	};
	Config.on_log = [](const std::string& Line) { UE_LOG(LogImmutableAudience, Verbose, TEXT("%s"), *FromStd(Line)); };

	(void)bFromSettings;
	const bool bOk = Report(Impl->Client.Init(Config), TEXT("Init"));
	if (bOk)
	{
		TryIdentifySteamUser();
		if (Settings->bCaptureDeepLinks)
		{
			StartDeepLinkCapture([Weak](const FString& LaunchUrl)
			{
				if (UImmutableAudienceSubsystem* Self = Weak.Get())
				{
					Self->HandleDeepLink(LaunchUrl);
				}
			});
		}
	}
	return bOk;
}

bool UImmutableAudienceSubsystem::IsInitialized() const
{
	return Impl.IsValid() && Impl->Client.initialized();
}

FString UImmutableAudienceSubsystem::GetSessionId() const
{
	return Impl.IsValid() ? FromStd(Impl->Client.SessionId()) : FString();
}

bool UImmutableAudienceSubsystem::Track(const FString& EventName, const TMap<FString, FString>& Properties)
{
	return Impl.IsValid() && Report(Impl->Client.Track(ToStd(EventName), Properties.Num() ? StringMap(Properties) : core::Value()), TEXT("Track"));
}

bool UImmutableAudienceSubsystem::TrackJson(const FString& EventName, const FString& PropertiesJson)
{
	if (!Impl.IsValid())
	{
		return false;
	}
	core::Value Properties;
	if (!PropertiesJson.IsEmpty() && !core::Value::Parse(ToStd(PropertiesJson), &Properties))
	{
		UE_LOG(LogImmutableAudience, Warning, TEXT("TrackJson: PropertiesJson is not valid JSON"));
		return false;
	}
	if (!Properties.IsNull() && !Properties.IsObject())
	{
		UE_LOG(LogImmutableAudience, Warning, TEXT("TrackJson: PropertiesJson must be a JSON object"));
		return false;
	}
	return Report(Impl->Client.Track(ToStd(EventName), Properties), TEXT("TrackJson"));
}

bool UImmutableAudienceSubsystem::TrackPurchase(const FString& Currency, const FString& Value, const FString& ItemId, const FString& ItemName, int32 Quantity, const FString& TransactionId)
{
	core::PurchaseEvent E;
	E.currency = ToStd(Currency);
	E.value = ToStd(Value);
	E.item_id = ToStd(ItemId);
	E.item_name = ToStd(ItemName);
	E.transaction_id = ToStd(TransactionId);
	if (Quantity > 0)
	{
		E.quantity = Quantity;
	}
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackPurchase")) && Report(Impl->Client.Track(Event), TEXT("TrackPurchase"));
}

bool UImmutableAudienceSubsystem::TrackPurchaseWithProof(const FString& Currency, const FString& Value, const FString& Store, const FString& ProductId, const FString& TransactionId, const FString& OriginalTransactionId, const FString& PurchaseToken, const FString& Environment)
{
	core::PurchaseEvent E;
	E.currency = ToStd(Currency);
	E.value = ToStd(Value);
	E.store = ToStd(Store);
	E.product_id = ToStd(ProductId);
	E.transaction_id = ToStd(TransactionId);
	E.original_transaction_id = ToStd(OriginalTransactionId);
	E.purchase_token = ToStd(PurchaseToken);
	E.environment = ToStd(Environment);
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackPurchaseWithProof")) && Report(Impl->Client.Track(Event), TEXT("TrackPurchaseWithProof"));
}

FString UImmutableAudienceSubsystem::GetPurchaseAccountId() const
{
	return Impl.IsValid() ? FromStd(Impl->Client.PurchaseAccountId()) : FString();
}

bool UImmutableAudienceSubsystem::TrackProgression(EImmutableProgressionStatus Status, const FString& World, const FString& Level, const FString& Stage, int32 Score, float DurationSec)
{
	core::ProgressionEvent E;
	E.status = Status == EImmutableProgressionStatus::Start ? core::ProgressionStatus::kStart
		: Status == EImmutableProgressionStatus::Complete ? core::ProgressionStatus::kComplete
		: core::ProgressionStatus::kFail;
	E.world = ToStd(World);
	E.level = ToStd(Level);
	E.stage = ToStd(Stage);
	// Blueprint has no "unset" for numbers: a score of 0 or a non-positive duration is omitted.
	if (Score != 0)
	{
		E.score = Score;
	}
	if (DurationSec > 0.f)
	{
		E.duration_sec = DurationSec;
	}
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackProgression")) && Report(Impl->Client.Track(Event), TEXT("TrackProgression"));
}

bool UImmutableAudienceSubsystem::TrackResource(EImmutableResourceFlow Flow, const FString& Currency, float Amount, const FString& ItemType, const FString& ItemId)
{
	core::ResourceEvent E;
	E.flow = Flow == EImmutableResourceFlow::Source ? core::ResourceFlow::kSource : core::ResourceFlow::kSink;
	E.currency = ToStd(Currency);
	E.amount = Amount;
	E.item_type = ToStd(ItemType);
	E.item_id = ToStd(ItemId);
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackResource")) && Report(Impl->Client.Track(Event), TEXT("TrackResource"));
}

bool UImmutableAudienceSubsystem::TrackAchievementUnlocked(const FString& AchievementId, const FString& AchievementName)
{
	core::AchievementUnlockedEvent E;
	E.achievement_id = ToStd(AchievementId);
	E.achievement_name = ToStd(AchievementName);
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackAchievementUnlocked")) && Report(Impl->Client.Track(Event), TEXT("TrackAchievementUnlocked"));
}

bool UImmutableAudienceSubsystem::TrackMilestoneReached(const FString& Name)
{
	core::MilestoneReachedEvent E;
	E.name = ToStd(Name);
	core::Event Event;
	return Impl.IsValid() && Report(E.Build(&Event), TEXT("TrackMilestoneReached")) && Report(Impl->Client.Track(Event), TEXT("TrackMilestoneReached"));
}

bool UImmutableAudienceSubsystem::Identify(const FString& UserId, EImmutableIdentityType IdentityType, const TMap<FString, FString>& Traits)
{
	return Impl.IsValid() && Report(Impl->Client.Identify(ToStd(UserId), ToCore(IdentityType), Traits.Num() ? StringMap(Traits) : core::Value()), TEXT("Identify"));
}

bool UImmutableAudienceSubsystem::Alias(const FString& FromId, EImmutableIdentityType FromType, const FString& ToId, EImmutableIdentityType ToType)
{
	return Impl.IsValid() && Report(Impl->Client.Alias(ToStd(FromId), ToCore(FromType), ToStd(ToId), ToCore(ToType)), TEXT("Alias"));
}

void UImmutableAudienceSubsystem::Reset()
{
	if (Impl.IsValid())
	{
		Impl->Client.Reset();
	}
}

void UImmutableAudienceSubsystem::TryIdentifySteamUser()
{
	// Same as the Unity SDK: at Full consent, identify the signed-in Steam user. The core ignores it below Full.
	if (Impl->Client.consent() != core::ConsentLevel::kFull || !IOnlineSubsystem::DoesInstanceExist(FName(TEXT("STEAM"))))
	{
		return;
	}
	IOnlineSubsystem* Steam = IOnlineSubsystem::Get(FName(TEXT("STEAM")));
	const IOnlineIdentityPtr Identity = Steam ? Steam->GetIdentityInterface() : nullptr;
	const FUniqueNetIdPtr Id = Identity.IsValid() ? Identity->GetUniquePlayerId(0) : nullptr;
	if (Id.IsValid() && Id->IsValid())
	{
		Impl->Client.Identify(ToStd(Id->ToString()), core::IdentityType::kSteam);
	}
}

bool UImmutableAudienceSubsystem::RequestTrackingAuthorization()
{
	if (!Impl.IsValid())
	{
		return false;
	}
	if (!GetDefault<UImmutableAudienceSettings>()->bEnableMobileAttribution)
	{
		UE_LOG(LogImmutableAudience, Warning, TEXT("RequestTrackingAuthorization: mobile attribution is off, so the answer will not be used."));
	}
	TWeakObjectPtr<UImmutableAudienceSubsystem> Weak(this);
	return RequestTrackingPrompt([Weak](int Status)
	{
		AsyncTask(ENamedThreads::GameThread, [Weak, Status]()
		{
			if (UImmutableAudienceSubsystem* Self = Weak.Get())
			{
				Self->OnTrackingPromptResult.Broadcast(FromStd(core::AttStatusToString(Status)));
				Self->Impl->Client.NotifyTrackingAuthorization(Status);
			}
		});
	});
}

void UImmutableAudienceSubsystem::EraseAndStop()
{
	if (Impl.IsValid())
	{
		Impl->Client.EraseAndStop();
	}
}

bool UImmutableAudienceSubsystem::HandleDeepLink(const FString& Url)
{
	return Impl.IsValid() && Report(Impl->Client.TrackDeepLink(ToStd(Url)), TEXT("HandleDeepLink"));
}

bool UImmutableAudienceSubsystem::UpdateSkanConversionValue(int32 FineValue, EImmutableSkanCoarseValue CoarseValue, bool bLockWindow)
{
	return Impl.IsValid() && Report(Impl->Client.UpdateSkanConversionValue(FineValue, ToCore(CoarseValue), bLockWindow), TEXT("UpdateSkanConversionValue"));
}

bool UImmutableAudienceSubsystem::RegisterPushToken(const FString& Token, EImmutablePushProvider Provider)
{
	const core::PushProvider P = Provider == EImmutablePushProvider::Fcm ? core::PushProvider::kFcm : core::PushProvider::kApns;
	return Impl.IsValid() && Report(Impl->Client.RegisterPushToken(ToStd(Token), P), TEXT("RegisterPushToken"));
}

bool UImmutableAudienceSubsystem::SetPushPermission(bool bGranted)
{
	return Impl.IsValid() && Report(Impl->Client.SetPushPermission(bGranted), TEXT("SetPushPermission"));
}

FImmutableAudienceStatus UImmutableAudienceSubsystem::GetStatus() const
{
	FImmutableAudienceStatus Out;
	if (Impl.IsValid())
	{
		const core::Client::Status S = Impl->Client.GetStatus();
		Out.bInitialized = S.initialized;
		Out.Consent = FromCore(S.consent);
		Out.QueuedOnDisk = static_cast<int32>(S.queued_on_disk);
		Out.ConsentSyncsPending = static_cast<int32>(S.consent_syncs_pending);
		Out.bEnabled = S.enabled;
		for (const std::string& W : S.warnings)
		{
			Out.Warnings.Add(FromStd(W));
		}
	}
	return Out;
}

void UImmutableAudienceSubsystem::NotifyTrackingAuthorizationChanged()
{
	if (Impl.IsValid())
	{
		Impl->Client.NotifyTrackingAuthorization();
	}
}

void UImmutableAudienceSubsystem::SetConsent(EImmutableConsentLevel Level)
{
	if (Impl.IsValid())
	{
		Impl->Client.SetConsent(ToCore(Level));
	}
}

EImmutableConsentLevel UImmutableAudienceSubsystem::GetConsent() const
{
	return Impl.IsValid() ? FromCore(Impl->Client.consent()) : EImmutableConsentLevel::None;
}

void UImmutableAudienceSubsystem::Flush()
{
	if (Impl.IsValid())
	{
		Impl->Client.Flush();
	}
}

void UImmutableAudienceSubsystem::BindLifecycle()
{
	// Like Unity: desktop pauses on focus loss only (an alt-tab must not roll the session on mobile, where focus
	// events also fire for the keyboard and notifications); mobile pauses on background only.
#if PLATFORM_IOS || PLATFORM_ANDROID
	// The OS may kill a backgrounded app without any further callback, so write the queue to disk and start a send now.
	BackgroundHandle = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddUObject(this, &UImmutableAudienceSubsystem::HandleBackground);
	ForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddUObject(this, &UImmutableAudienceSubsystem::HandleResume);
#else
	PauseHandle = FCoreDelegates::ApplicationWillDeactivateDelegate.AddUObject(this, &UImmutableAudienceSubsystem::HandlePause);
	ResumeHandle = FCoreDelegates::ApplicationHasReactivatedDelegate.AddUObject(this, &UImmutableAudienceSubsystem::HandleResume);
#endif
	// Best effort only: mobile does not reliably deliver this, which is why background persists the queue itself. The
	// accessor replaces the public delegate member, which 5.5 deprecates and 5.8 removes.
	TerminateHandle = FCoreDelegates::GetApplicationWillTerminateDelegate().AddLambda(
		[this]()
		{
			if (Impl.IsValid())
			{
				Impl->Client.Shutdown();
			}
		});
}

void UImmutableAudienceSubsystem::UnbindLifecycle()
{
	// Removing a handle that was never added is a no-op.
	FCoreDelegates::ApplicationWillDeactivateDelegate.Remove(PauseHandle);
	FCoreDelegates::ApplicationHasReactivatedDelegate.Remove(ResumeHandle);
	FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(BackgroundHandle);
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ForegroundHandle);
	FCoreDelegates::GetApplicationWillTerminateDelegate().Remove(TerminateHandle);
}

void UImmutableAudienceSubsystem::HandlePause()
{
	if (Impl.IsValid())
	{
		Impl->Client.OnPause();
	}
}

void UImmutableAudienceSubsystem::HandleBackground()
{
	if (Impl.IsValid())
	{
		Impl->Client.OnBackground();
	}
}

void UImmutableAudienceSubsystem::HandleResume()
{
	if (Impl.IsValid())
	{
		Impl->Client.OnResume();
	}
}
