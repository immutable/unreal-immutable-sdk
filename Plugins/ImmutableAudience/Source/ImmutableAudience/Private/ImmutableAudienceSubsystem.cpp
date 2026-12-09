#include "ImmutableAudienceSubsystem.h"

#include "Engine/GameInstance.h"
#include "GeneralProjectSettings.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "HAL/PlatformProperties.h"
#include "ImmutableAudienceCore/Audience.h"
#include "AttributionProviders.h"
#include "AudienceSettingsMapping.h"
#include "ButtonClickCapture.h"
#include "DeviceInfo.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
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
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Stats/Stats.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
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
	FButtonClickCapture Buttons;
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

EImmutableIdentityType FromCore(core::IdentityType T)
{
	switch (T)
	{
	case core::IdentityType::kPassport: return EImmutableIdentityType::Passport;
	case core::IdentityType::kSteam: return EImmutableIdentityType::Steam;
	case core::IdentityType::kEpic: return EImmutableIdentityType::Epic;
	case core::IdentityType::kGoogle: return EImmutableIdentityType::Google;
	case core::IdentityType::kApple: return EImmutableIdentityType::Apple;
	case core::IdentityType::kDiscord: return EImmutableIdentityType::Discord;
	case core::IdentityType::kEmail: return EImmutableIdentityType::Email;
	default: return EImmutableIdentityType::Custom;
	}
}

bool ToCore(EImmutableAchievementType T, core::AchievementType& Out)
{
	switch (T)
	{
	case EImmutableAchievementType::Onboarding: Out = core::AchievementType::kOnboarding; return true;
	case EImmutableAchievementType::Progression: Out = core::AchievementType::kProgression; return true;
	case EImmutableAchievementType::Mastery: Out = core::AchievementType::kMastery; return true;
	case EImmutableAchievementType::Social: Out = core::AchievementType::kSocial; return true;
	case EImmutableAchievementType::Collection: Out = core::AchievementType::kCollection; return true;
	default: return false;
	}
}

/** The map or sublevel name without the Play In Editor prefix, so editor and packaged runs report the same name. */
FString LevelName(const UPackage* Package)
{
	return UWorld::RemovePIEPrefix(FPackageName::GetShortName(Package->GetName()));
}

/** False for the pieces of a big world (World Partition cells, Level Instances): they stream in and out as the player moves, so they are not screens. */
bool IsContentLevel(const ULevel* Level, const UWorld* World)
{
	if (Level->IsWorldPartitionRuntimeCell())
	{
		return false;
	}
	for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
	{
		if (Streaming && Streaming->GetLoadedLevel() == Level)
		{
			return !Streaming->GetClass()->GetName().Contains(TEXT("LevelInstance"));
		}
	}
	return true;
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
	UnbindLifecycle();
	if (Impl.IsValid())
	{
		// Persists queued events; they are sent on the next launch. Sending needs the
		// event loop, which is already stopping here.
		Shutdown();
		Impl.Reset();
	}
	Super::Deinitialize();
}

void UImmutableAudienceSubsystem::Shutdown()
{
	if (Impl.IsValid())
	{
		StopButtonCapture();
		Impl->Client.Shutdown();
	}
}

void UImmutableAudienceSubsystem::Tick(float DeltaTime)
{
	if (Impl.IsValid())
	{
		Impl->Client.Tick();
		Impl->Buttons.Tick(DeltaTime);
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
	if (Impl->Client.initialized())
	{
		// A second start would replace the attribution provider the running client still points at.
		UE_LOG(LogImmutableAudience, Warning, TEXT("Init was called while the SDK is already running, so it was ignored. Call Shutdown first to start it again."));
		return true;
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
		Config.distribution_platform = "playstation";  // the backend reads distribution_platform as a plain string
#elif (defined(PLATFORM_XSX) && PLATFORM_XSX) || (defined(PLATFORM_XBOXONE) && PLATFORM_XBOXONE)
		Config.distribution_platform = "xbox";
#elif defined(PLATFORM_SWITCH) && PLATFORM_SWITCH
		Config.distribution_platform = "switch";
#endif
	}
	Config.test_mode = IsTestTraffic(Settings->bTestMode, GIsEditor);
	Config.flush_interval_seconds = Settings->FlushIntervalSeconds;
	Config.flush_size = Settings->FlushSize;
	Config.base_url = ToStd(Settings->BaseUrl);
	Config.autocapture = AutocaptureFromSettings(*Settings);
	if (Settings->bEnableMobileAttribution)
	{
		Impl->Attribution = MakePlatformAttribution();  // null where the platform has none
		Config.enable_mobile_attribution = Impl->Attribution != nullptr;
		Config.attribution = Impl->Attribution.get();
		Config.att_wait_seconds = Settings->AttWaitSeconds;
	}

	// Mirrors the Unity SDK's launch properties and message context.
	Config.launch_properties.Set("version", ToStd(GetDefault<UGeneralProjectSettings>()->ProjectVersion));
	CollectDeviceContext(Config.context, Config.launch_properties);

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
	Config.on_warning = [](const std::string& Line) { UE_LOG(LogImmutableAudience, Warning, TEXT("%s"), *FromStd(Line)); };

	(void)bFromSettings;
	const bool bOk = Report(Impl->Client.Init(Config), TEXT("Init"));
	if (bOk)
	{
		TryIdentifySteamUser();
		StartButtonCapture();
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

FString UImmutableAudienceSubsystem::GetUserId() const
{
	return Impl.IsValid() ? FromStd(Impl->Client.UserId()) : FString();
}

bool UImmutableAudienceSubsystem::GetCurrentIdentityType(EImmutableIdentityType& OutIdentityType) const
{
	const std::optional<core::IdentityType> Type = Impl.IsValid() ? Impl->Client.CurrentIdentityType() : std::nullopt;
	if (!Type)
	{
		return false;
	}
	OutIdentityType = FromCore(*Type);
	return true;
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

bool UImmutableAudienceSubsystem::TrackAchievementUnlocked(const FString& AchievementId, const FString& AchievementName, EImmutableAchievementType AchievementType)
{
	core::AchievementUnlockedEvent E;
	E.achievement_id = ToStd(AchievementId);
	E.achievement_name = ToStd(AchievementName);
	core::AchievementType Type;
	if (ToCore(AchievementType, Type))
	{
		E.achievement_type = Type;
	}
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

void UImmutableAudienceSubsystem::FlushAsync(const FImmutableAudienceOnFlushComplete& OnComplete)
{
	FlushAsync([OnComplete](bool bSuccess, const FString& Error) { OnComplete.ExecuteIfBound(bSuccess, Error); });
}

void UImmutableAudienceSubsystem::FlushAsync(TFunction<void(bool bSuccess, const FString& Error)> OnComplete)
{
	if (!Impl.IsValid())
	{
		if (OnComplete)
		{
			OnComplete(false, TEXT("Audience is not running here (dedicated server, commandlet, or the editor without Enable In Editor)."));
		}
		return;
	}
	Impl->Client.Flush(
		[OnComplete = MoveTemp(OnComplete)](const core::FlushResult& Result)
		{
			if (OnComplete)
			{
				OnComplete(Result.ok, FromStd(Result.message));
			}
		});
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
	// Kept for the subsystem's whole life, like Unity's scene hooks, so a map seen before Init still sets previous_scene_name.
	PostLoadMapHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UImmutableAudienceSubsystem::HandlePostLoadMap);
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UImmutableAudienceSubsystem::HandleLevelAdded);
	LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UImmutableAudienceSubsystem::HandleLevelRemoved);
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
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(PostLoadMapHandle);
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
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

bool UImmutableAudienceSubsystem::IsOwnWorld(const UWorld* World) const
{
	// PIE clients share one process, so a load in another client's world must not count here.
	return World && World->IsGameWorld() && World->GetGameInstance() == GetGameInstance();
}

void UImmutableAudienceSubsystem::HandlePostLoadMap(UWorld* World)
{
	if (Impl.IsValid() && IsOwnWorld(World))
	{
		MapWorld = World;
		Impl->Client.OnSceneLoaded(ToStd(LevelName(World->GetOutermost())), /*additive*/ false);
	}
}

void UImmutableAudienceSubsystem::HandleLevelAdded(ULevel* Level, UWorld* World)
{
	// The persistent level is the map itself, which HandlePostLoadMap reports. Sublevels that load while a map is still
	// loading come before that report, so they are left out rather than filed under the old map.
	if (Impl.IsValid() && Level && !Level->IsPersistentLevel() && IsOwnWorld(World) && World == MapWorld.Get() && IsContentLevel(Level, World))
	{
		Impl->Client.OnSceneLoaded(ToStd(LevelName(Level->GetOutermost())), /*additive*/ true, static_cast<int64>(reinterpret_cast<UPTRINT>(Level)));
	}
}

void UImmutableAudienceSubsystem::HandleLevelRemoved(ULevel* Level, UWorld* World)
{
	if (Impl.IsValid() && Level && !Level->IsPersistentLevel() && IsOwnWorld(World))
	{
		Impl->Client.OnSceneUnloaded(static_cast<int64>(reinterpret_cast<UPTRINT>(Level)));
	}
}

void UImmutableAudienceSubsystem::StartButtonCapture()
{
	if (!Impl.IsValid() || !Impl->Client.IsAutocaptureEnabled(core::AutocaptureGroup::kButtonClicks))
	{
		return;
	}
	TWeakObjectPtr<UImmutableAudienceSubsystem> Weak(this);
	Impl->Buttons.Start(
		[Weak](const FString& ElementId, const UWorld* World)
		{
			// Every PIE client listens to every button in the process: count a click only for the client it happened in.
			if (const UImmutableAudienceSubsystem* Self = Weak.Get())
			{
				if (Self->Impl.IsValid() && Self->IsOwnWorld(World))
				{
					Self->Impl->Client.OnButtonClicked(ToStd(ElementId));
				}
			}
		});
}

void UImmutableAudienceSubsystem::StopButtonCapture()
{
	if (Impl.IsValid())
	{
		Impl->Buttons.Stop();
	}
}
