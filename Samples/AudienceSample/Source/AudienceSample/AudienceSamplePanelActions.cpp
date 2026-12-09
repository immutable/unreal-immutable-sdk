#include "AudienceSamplePanel.h"

#include "AudienceSampleCalls.h"
#include "AudienceSampleEvents.h"
#include "AudienceSampleLogTap.h"
#include "AudienceSampleNames.h"

#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ImmutableAudienceSettings.h"
#include "ImmutableAudienceSubsystem.h"
#include "Misc/DateTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"

DEFINE_LOG_CATEGORY_STATIC(LogAudienceSample, Log, All);

namespace Names = AudienceSampleNames;
namespace Labels = AudienceSampleLogLabels;

namespace
{
// Never resolves (the .invalid top level is reserved), so nothing can reach a server while the SDK points at it.
const TCHAR* const UnreachableUrl = TEXT("https://audience-sample.invalid");
constexpr int32 MaxLogRows = 1000;

FString ConsentName(EImmutableConsentLevel Level)
{
	switch (Level)
	{
	case EImmutableConsentLevel::Anonymous: return TEXT("anonymous");
	case EImmutableConsentLevel::Full: return TEXT("full");
	default: return TEXT("none");
	}
}

bool ConsentFromName(const FString& Name, EImmutableConsentLevel& Out)
{
	if (Name == TEXT("none"))
	{
		Out = EImmutableConsentLevel::None;
	}
	else if (Name == TEXT("anonymous"))
	{
		Out = EImmutableConsentLevel::Anonymous;
	}
	else if (Name == TEXT("full"))
	{
		Out = EImmutableConsentLevel::Full;
	}
	else
	{
		return false;
	}
	return true;
}

FString IdentityName(EImmutableIdentityType Type)
{
	switch (Type)
	{
	case EImmutableIdentityType::Passport: return TEXT("passport");
	case EImmutableIdentityType::Steam: return TEXT("steam");
	case EImmutableIdentityType::Epic: return TEXT("epic");
	case EImmutableIdentityType::Google: return TEXT("google");
	case EImmutableIdentityType::Apple: return TEXT("apple");
	case EImmutableIdentityType::Discord: return TEXT("discord");
	case EImmutableIdentityType::Email: return TEXT("email");
	default: return TEXT("custom");
	}
}

EImmutableIdentityType IdentityFromName(const FString& Name)
{
	struct FKnown
	{
		const TCHAR* Name;
		EImmutableIdentityType Type;
	};
	static const FKnown Known[] = {
		{ TEXT("passport"), EImmutableIdentityType::Passport },
		{ TEXT("steam"), EImmutableIdentityType::Steam },
		{ TEXT("epic"), EImmutableIdentityType::Epic },
		{ TEXT("google"), EImmutableIdentityType::Google },
		{ TEXT("apple"), EImmutableIdentityType::Apple },
		{ TEXT("discord"), EImmutableIdentityType::Discord },
		{ TEXT("email"), EImmutableIdentityType::Email },
	};
	for (const FKnown& Entry : Known)
	{
		if (Name == Entry.Name)
		{
			return Entry.Type;
		}
	}
	return EImmutableIdentityType::Custom;
}

FString ErrorName(EImmutableAudienceErrorCode Code)
{
	switch (Code)
	{
	case EImmutableAudienceErrorCode::ValidationRejected: return TEXT("ValidationRejected");
	case EImmutableAudienceErrorCode::ConsentSyncFailed: return TEXT("ConsentSyncFailed");
	case EImmutableAudienceErrorCode::NetworkError: return TEXT("NetworkError");
	case EImmutableAudienceErrorCode::ConsentPersistFailed: return TEXT("ConsentPersistFailed");
	default: return TEXT("FlushFailed");
	}
}

int32 PositiveOr(const FString& Text, int32 Fallback)
{
	const int32 Value = FCString::Atoi(*Text);
	return Value > 0 ? Value : Fallback;
}

/** Keeps the key prefix, which says test or live, and hides the rest. */
FString RedactKey(const FString& Key)
{
	constexpr int32 KeptChars = 16;
	return Key.Len() <= KeptChars ? FString(TEXT("****")) : Key.Left(KeptChars) + TEXT("...****");
}

FString Describe(const TMap<FString, FString>& Values)
{
	TArray<FString> Parts;
	for (const TPair<FString, FString>& Pair : Values)
	{
		Parts.Add(Pair.Key + TEXT("=") + Pair.Value);
	}
	return TEXT("{") + FString::Join(Parts, TEXT(", ")) + TEXT("}");
}

/** A JSON object as the string map Track and Identify take. Numbers and booleans become text; nested values are not allowed. */
bool JsonToStringMap(const FString& Text, TMap<FString, FString>& Out, FString& Problem)
{
	if (Text.IsEmpty())
	{
		return true;
	}
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
	{
		Problem = TEXT("not a JSON object");
		return false;
	}
	// The map key type differs between engine versions (FString before 5.8), so convert it explicitly instead of naming the pair type.
	for (const auto& Pair : Object->Values)
	{
		const FString Key(Pair.Key);
		const TSharedPtr<FJsonValue>& Value = Pair.Value;
		if (!Value.IsValid() || (Value->Type != EJson::String && Value->Type != EJson::Number && Value->Type != EJson::Boolean))
		{
			Problem = FString::Printf(TEXT("\"%s\" is not a string, number or boolean"), *Key);
			return false;
		}
		Out.Add(Key, Value->AsString());
	}
	return true;
}

FLinearColor KindColor(EAudienceLogKind Kind, EAudienceLogSource Source)
{
	switch (Kind)
	{
	case EAudienceLogKind::Ok: return FLinearColor(0.55f, 0.85f, 0.60f);
	case EAudienceLogKind::Warn: return FLinearColor(0.95f, 0.75f, 0.35f);
	case EAudienceLogKind::Err: return FLinearColor(0.95f, 0.45f, 0.45f);
	default: return Source == EAudienceLogSource::Sdk ? FLinearColor(0.55f, 0.75f, 0.95f) : FLinearColor(0.75f, 0.78f, 0.84f);
	}
}
}  // namespace

// setup and the SDK

void UAudienceSamplePanel::Setup(UGameInstance* InGameInstance, const FAudienceSampleOptions& InOptions)
{
	GameInstance = InGameInstance;
	Options = InOptions;

	SetTextOf(Names::PublishableKey, Options.PublishableKey);
	SetTextOf(Names::BaseUrl, Options.BaseUrl);
	if (UCheckBox* TestMode = FindNamed<UCheckBox>(Names::TestMode))
	{
		TestMode->SetIsChecked(Options.bTestMode);
	}
	if (UComboBoxString* Consent = FindNamed<UComboBoxString>(Names::InitialConsent))
	{
		Consent->SetSelectedOption(ConsentName(Options.Consent));
	}

	LogTap = MakeShared<FAudienceSampleLogTap>();
	if (UImmutableAudienceSubsystem* Sdk = GetSdk())
	{
		Sdk->OnError.AddDynamic(this, &UAudienceSamplePanel::HandleSdkError);
		AppendLog(TEXT("sample"), TEXT("Ready. Set a key in the Setup tab and press Init."), EAudienceLogKind::Info);
	}
	else
	{
		AppendLog(TEXT("sample"), TEXT("The Audience subsystem was not created, so every button will fail. It is off in the editor unless Enable In Editor is on, and in commandlets. Run the sample with -game."), EAudienceLogKind::Warn);
	}

	if (Options.bAutoInit)
	{
		if (Options.PublishableKey.IsEmpty())
		{
			AppendLog(Labels::Init, TEXT("-AudienceAutoInit was given but no publishable key is set."), EAudienceLogKind::Err);
		}
		else
		{
			OnInit(false);
		}
	}
	UpdateStatus();
}

UImmutableAudienceSubsystem* UAudienceSamplePanel::GetSdk() const
{
	return GameInstance.IsValid() ? GameInstance->GetSubsystem<UImmutableAudienceSubsystem>() : nullptr;
}

bool UAudienceSamplePanel::UseBlueprintPath() const
{
	return IsChecked(Names::UseBlueprintPath);
}

void UAudienceSamplePanel::ApplySettings(const FString& BaseUrl)
{
	// The plugin reads its settings from this object when Init runs, so the sample changes them in memory first. Nothing is saved.
	UImmutableAudienceSettings* Settings = GetMutableDefault<UImmutableAudienceSettings>();
	if (!SavedSettings.IsValid())
	{
		SavedSettings = MakeShared<FAudienceSettingsSnapshot>();
		SavedSettings->PublishableKey = Settings->PublishableKey;
		SavedSettings->DefaultConsent = Settings->DefaultConsent;
		SavedSettings->BaseUrl = Settings->BaseUrl;
		SavedSettings->bTestMode = Settings->bTestMode;
		SavedSettings->FlushIntervalSeconds = Settings->FlushIntervalSeconds;
		SavedSettings->FlushSize = Settings->FlushSize;
		SavedSettings->bTrackLevelEvents = Settings->bTrackLevelEvents;
		SavedSettings->bTrackFirstLaunch = Settings->bTrackFirstLaunch;
		SavedSettings->bTrackAppUpdated = Settings->bTrackAppUpdated;
		SavedSettings->bTrackButtonClicks = Settings->bTrackButtonClicks;
	}
	Settings->PublishableKey = TextOf(Names::PublishableKey);
	ConsentFromName(ChoiceOf(Names::InitialConsent), Settings->DefaultConsent);
	Settings->BaseUrl = BaseUrl;
	Settings->bTestMode = IsChecked(Names::TestMode);
	Settings->FlushIntervalSeconds = PositiveOr(TextOf(Names::FlushInterval), 5);
	Settings->FlushSize = PositiveOr(TextOf(Names::FlushSize), 20);
	Settings->bTrackLevelEvents = IsChecked(Names::AutocaptureScenes);
	Settings->bTrackFirstLaunch = IsChecked(Names::AutocaptureFirstLaunch);
	Settings->bTrackAppUpdated = IsChecked(Names::AutocaptureAppUpdated);
	Settings->bTrackButtonClicks = IsChecked(Names::AutocaptureButtonClicks);

	// The SDK writes most of what it does at Verbose, and the engine hides that until the category is raised.
	const bool bDebug = IsChecked(Names::Debug);
	if (GEngine)
	{
		GEngine->Exec(nullptr, bDebug ? TEXT("Log LogImmutableAudience Verbose") : TEXT("Log LogImmutableAudience Log"));
		// Only the engine log file gets the HTTP detail: the pane shows the SDK's lines, as the Unity sample does.
		GEngine->Exec(nullptr, bDebug ? TEXT("Log LogHttp Verbose") : TEXT("Log LogHttp Log"));
	}
}

void UAudienceSamplePanel::RestoreSettings()
{
	if (!SavedSettings.IsValid())
	{
		return;
	}
	// In the editor this object outlives the game, and a later save of Project Settings would write the typed key to disk.
	UImmutableAudienceSettings* Settings = GetMutableDefault<UImmutableAudienceSettings>();
	Settings->PublishableKey = SavedSettings->PublishableKey;
	Settings->DefaultConsent = SavedSettings->DefaultConsent;
	Settings->BaseUrl = SavedSettings->BaseUrl;
	Settings->bTestMode = SavedSettings->bTestMode;
	Settings->FlushIntervalSeconds = SavedSettings->FlushIntervalSeconds;
	Settings->FlushSize = SavedSettings->FlushSize;
	Settings->bTrackLevelEvents = SavedSettings->bTrackLevelEvents;
	Settings->bTrackFirstLaunch = SavedSettings->bTrackFirstLaunch;
	Settings->bTrackAppUpdated = SavedSettings->bTrackAppUpdated;
	Settings->bTrackButtonClicks = SavedSettings->bTrackButtonClicks;
	SavedSettings.Reset();
}

void UAudienceSamplePanel::Act(const TCHAR* Label, TFunctionRef<EAudienceLogKind(FAudienceSdkCalls&, FString&)> Body, bool bNeedsRunning)
{
	UImmutableAudienceSubsystem* Sdk = GetSdk();
	if (!Sdk)
	{
		AppendLog(Label, TEXT("The Audience subsystem was not created, so there is nothing to call. Run the sample with -game."), EAudienceLogKind::Err);
		return;
	}
	if (bNeedsRunning && !Sdk->IsInitialized())
	{
		// The SDK ignores these calls before Init without saying so.
		AppendLog(Label, TEXT("The SDK is not initialised, so the call did nothing. Press Init first."), EAudienceLogKind::Err);
		return;
	}
	FAudienceSdkCalls Calls(*Sdk, UseBlueprintPath());
	FString Detail;
	EAudienceLogKind Kind = Body(Calls, Detail);
	if (!Calls.GetRouteError().IsEmpty())
	{
		Kind = EAudienceLogKind::Err;
		Detail += TEXT(" The Blueprint path could not make the call: ") + Calls.GetRouteError();
	}
	AppendLog(Label, FString::Printf(TEXT("[%s] %s"), Calls.IsBlueprintPath() ? TEXT("Blueprint") : TEXT("C++"), *Detail), Kind);
	UpdateStatus();
}

// actions

void UAudienceSamplePanel::OnInit(bool bFromSettings)
{
	const FString Key = TextOf(Names::PublishableKey);
	EImmutableConsentLevel Consent = EImmutableConsentLevel::Anonymous;
	ConsentFromName(ChoiceOf(Names::InitialConsent), Consent);
	const FString BaseUrl = TextOf(Names::BaseUrl);
	ApplySettings(BaseUrl);

	Act(bFromSettings ? Labels::InitSettings : Labels::Init, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		const bool bWasRunning = GetSdk()->IsInitialized();
		Detail = FString::Printf(TEXT("%s key=%s consent=%s baseUrl=%s testMode=%s flush=%ss/%s"), bFromSettings ? TEXT("Init()") : TEXT("InitWithKey()"),
			*RedactKey(Key), *ConsentName(Consent), BaseUrl.IsEmpty() ? TEXT("(production)") : *BaseUrl,
			IsChecked(Names::TestMode) ? TEXT("true") : TEXT("false"), *FString::FromInt(GetDefault<UImmutableAudienceSettings>()->FlushIntervalSeconds),
			*FString::FromInt(GetDefault<UImmutableAudienceSettings>()->FlushSize));
		const bool bOk = bFromSettings ? Calls.Init() : Calls.InitWithKey(Key, Consent);
		if (!bOk)
		{
			Detail += TEXT(" The SDK returned false: it needs a key. See the sdk lines.");
			return EAudienceLogKind::Err;
		}
		if (bWasRunning)
		{
			Detail += TEXT(" Already running, so the SDK ignored it. Press Shutdown first to start it again with these settings.");
			return EAudienceLogKind::Warn;
		}
		ActiveBaseUrl = BaseUrl;
		for (const FString& Warning : GetSdk()->GetStatus().Warnings)
		{
			AppendLog(Labels::Init, TEXT("setup: ") + Warning, EAudienceLogKind::Warn);
		}
		return EAudienceLogKind::Ok;
	});
}

void UAudienceSamplePanel::OnShutdown()
{
	Act(Labels::Shutdown, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.Shutdown();
		ClearIdentityMirror();
		Detail = TEXT("Shutdown(): session ended, unsent events saved to disk for the next Init");
		return EAudienceLogKind::Ok;
	});
}

void UAudienceSamplePanel::OnReset()
{
	Act(Labels::Reset, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.Reset();
		ClearIdentityMirror();
		Detail = TEXT("Reset(): user id cleared, unsent events dropped, anonymous id rotated, new session");
		return EAudienceLogKind::Ok;
	}, true);
}

void UAudienceSamplePanel::OnFlush()
{
	Act(Labels::Flush, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.FlushAsync(*this, GET_FUNCTION_NAME_CHECKED(UAudienceSamplePanel, HandleFlushComplete));
		Detail = TEXT("FlushAsync(): requested. The result is logged when the send ends.");
		return EAudienceLogKind::Info;
	});
}

void UAudienceSamplePanel::HandleFlushComplete(bool bSuccess, const FString& Error)
{
	AppendLog(Labels::Flush, bSuccess ? FString(TEXT("FlushAsync() finished: everything queued was sent")) : TEXT("FlushAsync() finished: ") + Error,
		bSuccess ? EAudienceLogKind::Ok : EAudienceLogKind::Err);
	UpdateStatus();
}

void UAudienceSamplePanel::OnFlushNoWait()
{
	Act(Labels::FlushNoWait, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.Flush();
		Detail = TEXT("Flush(): started. It reports nothing back, so watch the queue in the status bar.");
		return EAudienceLogKind::Info;
	}, true);
}

void UAudienceSamplePanel::OnConsent(EImmutableConsentLevel Level)
{
	Act(Labels::SetConsent, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		const EImmutableConsentLevel Before = GetSdk()->GetConsent();
		Calls.SetConsent(Level);
		if (Level != EImmutableConsentLevel::Full)
		{
			ClearIdentityMirror();
		}
		Detail = FString::Printf(TEXT("SetConsent(): %s -> %s"), *ConsentName(Before), *ConsentName(Level));
		if (Level == EImmutableConsentLevel::None)
		{
			Detail += TEXT(". Tracking stops and the anonymous id is deleted; events already queued are kept.");
		}
		return EAudienceLogKind::Ok;
	}, true);
}

bool UAudienceSamplePanel::CheckConsentForTrack(FString& Problem) const
{
	const UImmutableAudienceSubsystem* Sdk = GetSdk();
	if (!Sdk || !Sdk->IsInitialized())
	{
		Problem = TEXT("The SDK is not initialised. Press Init first.");
		return false;
	}
	if (Sdk->GetConsent() == EImmutableConsentLevel::None)
	{
		Problem = TEXT("Dropped before the call: consent is none. Raise it to anonymous or full to queue events.");
		return false;
	}
	return true;
}

void UAudienceSamplePanel::OnSendEvent(int32 SpecIndex)
{
	const TArray<FAudienceEventSpec>& Catalogue = GetAudienceEventCatalogue();
	if (!Catalogue.IsValidIndex(SpecIndex))
	{
		return;
	}
	const FAudienceEventSpec& Spec = Catalogue[SpecIndex];

	TMap<FString, FString> Values;  // the non-empty fields, by key
	FString BadNumber;
	for (const FAudienceEventField& Field : Spec.Fields)
	{
		const FString InputName = Names::TypedEventField(Spec.Name, Field.Key).ToString();
		FString Value = Field.Kind == EAudienceFieldKind::Choice ? ChoiceOf(*InputName) : TextOf(*InputName);
		if (Value == NotSetChoice)
		{
			Value.Reset();
		}
		if (Field.Kind == EAudienceFieldKind::Number && !Value.IsEmpty() && !FCString::IsNumeric(*Value))
		{
			BadNumber = Field.Key;
		}
		if (!Value.IsEmpty())
		{
			Values.Add(Field.Key, Value);
		}
	}

	Act(Labels::Track, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Detail = Spec.Name;
		if (!CheckConsentForTrack(Detail))
		{
			return EAudienceLogKind::Err;
		}
		if (!BadNumber.IsEmpty())
		{
			Detail = FString::Printf(TEXT("%s: %s is not a number"), *Spec.Name, *BadNumber);
			return EAudienceLogKind::Err;
		}
		const auto Get = [&Values](const TCHAR* Key) { const FString* Found = Values.Find(Key); return Found ? *Found : FString(); };
		const FString Fields = Describe(Values);

		bool bOk = false;
		if (Spec.Name == TEXT("purchase"))
		{
			Detail = TEXT("purchase via TrackPurchase ") + Fields;
			bOk = Calls.TrackPurchase(Get(TEXT("currency")), Get(TEXT("value")), Get(TEXT("itemId")), Get(TEXT("itemName")), FCString::Atoi(*Get(TEXT("quantity"))), Get(TEXT("transactionId")));
		}
		else if (Spec.Name == TEXT("progression"))
		{
			const FString Status = Get(TEXT("status"));
			const EImmutableProgressionStatus Parsed = Status == TEXT("complete") ? EImmutableProgressionStatus::Complete
				: Status == TEXT("fail") ? EImmutableProgressionStatus::Fail
				: EImmutableProgressionStatus::Start;
			Detail = TEXT("progression via TrackProgression ") + Fields;
			bOk = Calls.TrackProgression(Parsed, Get(TEXT("world")), Get(TEXT("level")), Get(TEXT("stage")), FCString::Atoi(*Get(TEXT("score"))), FCString::Atof(*Get(TEXT("durationSec"))));
		}
		else if (Spec.Name == TEXT("resource"))
		{
			const EImmutableResourceFlow Flow = Get(TEXT("flow")) == TEXT("source") ? EImmutableResourceFlow::Source : EImmutableResourceFlow::Sink;
			Detail = TEXT("resource via TrackResource ") + Fields;
			bOk = Calls.TrackResource(Flow, Get(TEXT("currency")), FCString::Atof(*Get(TEXT("amount"))), Get(TEXT("itemType")), Get(TEXT("itemId")));
		}
		else if (Spec.Name == TEXT("achievement_unlocked"))
		{
			const FString Type = Get(TEXT("achievementType"));
			EImmutableAchievementType Parsed = EImmutableAchievementType::None;
			if (Type == TEXT("onboarding"))
			{
				Parsed = EImmutableAchievementType::Onboarding;
			}
			else if (Type == TEXT("progression"))
			{
				Parsed = EImmutableAchievementType::Progression;
			}
			else if (Type == TEXT("mastery"))
			{
				Parsed = EImmutableAchievementType::Mastery;
			}
			else if (Type == TEXT("social"))
			{
				Parsed = EImmutableAchievementType::Social;
			}
			else if (Type == TEXT("collection"))
			{
				Parsed = EImmutableAchievementType::Collection;
			}
			Detail = TEXT("achievement_unlocked via TrackAchievementUnlocked ") + Fields;
			bOk = Calls.TrackAchievementUnlocked(Get(TEXT("achievementId")), Get(TEXT("achievementName")), Parsed);
		}
		else if (Spec.Name == TEXT("milestone_reached"))
		{
			Detail = TEXT("milestone_reached via TrackMilestoneReached ") + Fields;
			bOk = Calls.TrackMilestoneReached(Get(TEXT("name")));
		}
		else
		{
			// The seven preset events have no typed function.
			Detail = Spec.Name + TEXT(" via Track ") + Fields;
			bOk = Calls.Track(Spec.Name, Values);
		}
		if (!bOk && Calls.GetRouteError().IsEmpty())
		{
			Detail += TEXT(". The SDK returned false: it rejected the arguments. See the sdk lines.");
		}
		return bOk ? EAudienceLogKind::Ok : EAudienceLogKind::Err;
	});
}

void UAudienceSamplePanel::OnCustomEvent(bool bAsStringMap)
{
	const FString EventName = TextOf(Names::CustomEventName);
	const FString PropsJson = TextOf(Names::CustomEventProps);
	Act(Labels::Track, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Detail = EventName;
		if (!CheckConsentForTrack(Detail))
		{
			return EAudienceLogKind::Err;
		}
		if (EventName.IsEmpty())
		{
			Detail = TEXT("An event name is required.");
			return EAudienceLogKind::Err;
		}
		bool bOk = false;
		if (bAsStringMap)
		{
			TMap<FString, FString> Properties;
			FString Problem;
			if (!JsonToStringMap(PropsJson, Properties, Problem))
			{
				Detail = TEXT("Properties: ") + Problem;
				return EAudienceLogKind::Err;
			}
			Detail = EventName + TEXT(" via Track ") + Describe(Properties);
			bOk = Calls.Track(EventName, Properties);
		}
		else
		{
			Detail = EventName + TEXT(" via TrackJson ") + (PropsJson.IsEmpty() ? FString(TEXT("(no properties)")) : PropsJson);
			bOk = Calls.TrackJson(EventName, PropsJson);
		}
		if (!bOk && Calls.GetRouteError().IsEmpty())
		{
			Detail += TEXT(". The SDK returned false: it rejected the arguments. See the sdk lines.");
		}
		return bOk ? EAudienceLogKind::Ok : EAudienceLogKind::Err;
	});
}

void UAudienceSamplePanel::OnIdentify()
{
	const FString Id = TextOf(Names::IdentityId);
	const EImmutableIdentityType Type = IdentityFromName(ChoiceOf(Names::IdentityType));
	const FString TraitsJson = TextOf(Names::IdentityTraits);
	Act(Labels::Identify, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		TMap<FString, FString> Traits;
		FString Problem;
		if (!JsonToStringMap(TraitsJson, Traits, Problem))
		{
			Detail = TEXT("Traits: ") + Problem;
			return EAudienceLogKind::Err;
		}
		const bool bOk = Calls.Identify(Id, Type, Traits);
		// The SDK ignores Identify below Full consent without saying so, so the user id is the only proof it took.
		const bool bAccepted = bOk && GetSdk()->GetUserId() == Id;
		Detail = FString::Printf(TEXT("Identify(): id=%s type=%s traits=%s accepted=%s"), *Id, *IdentityName(Type), *Describe(Traits), bAccepted ? TEXT("true") : TEXT("false"));
		if (bAccepted)
		{
			MirrorTraits = Describe(Traits);
			return EAudienceLogKind::Ok;
		}
		Detail += bOk ? TEXT(". Not accepted: Identify needs Full consent.") : TEXT(". The SDK returned false: it rejected the id. See the sdk lines.");
		return bOk ? EAudienceLogKind::Warn : EAudienceLogKind::Err;
	}, true);
}

void UAudienceSamplePanel::OnIdentifyTraits()
{
	const FString TraitsJson = TextOf(Names::TraitsUpdate);
	Act(Labels::IdentifyTraits, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		const FString UserId = GetSdk()->GetUserId();
		if (UserId.IsEmpty())
		{
			Detail = TEXT("No active identity. Identify a user first.");
			return EAudienceLogKind::Err;
		}
		TMap<FString, FString> Traits;
		FString Problem;
		if (!JsonToStringMap(TraitsJson, Traits, Problem) || Traits.Num() == 0)
		{
			Detail = TEXT("Traits: ") + (Problem.IsEmpty() ? FString(TEXT("at least one trait is required")) : Problem);
			return EAudienceLogKind::Err;
		}
		EImmutableIdentityType Type = EImmutableIdentityType::Custom;
		GetSdk()->GetCurrentIdentityType(Type);
		const bool bOk = Calls.Identify(UserId, Type, Traits);
		Detail = FString::Printf(TEXT("Identify(): id=%s type=%s traits=%s"), *UserId, *IdentityName(Type), *Describe(Traits));
		if (bOk)
		{
			MirrorTraits = Describe(Traits);
		}
		return bOk ? EAudienceLogKind::Ok : EAudienceLogKind::Err;
	});
}

void UAudienceSamplePanel::OnAlias()
{
	const FString FromId = TextOf(Names::AliasFromId);
	const FString ToId = TextOf(Names::AliasToId);
	const EImmutableIdentityType FromType = IdentityFromName(ChoiceOf(Names::AliasFromType));
	const EImmutableIdentityType ToType = IdentityFromName(ChoiceOf(Names::AliasToType));
	Act(Labels::Alias, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		const bool bOk = Calls.Alias(FromId, FromType, ToId, ToType);
		Detail = FString::Printf(TEXT("Alias(): %s:%s -> %s:%s"), *IdentityName(FromType), *FromId, *IdentityName(ToType), *ToId);
		if (!bOk)
		{
			Detail += TEXT(". The SDK returned false: it rejected the ids. See the sdk lines.");
			return EAudienceLogKind::Err;
		}
		if (GetSdk()->GetConsent() != EImmutableConsentLevel::Full)
		{
			Detail += TEXT(". Ignored: Alias needs Full consent.");
			return EAudienceLogKind::Warn;
		}
		MirrorAliases.Add(FString::Printf(TEXT("%s:%s -> %s:%s"), *IdentityName(FromType), *FromId, *IdentityName(ToType), *ToId));
		return EAudienceLogKind::Ok;
	}, true);
}

void UAudienceSamplePanel::OnEraseAndStop()
{
	Act(Labels::EraseAndStop, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.EraseAndStop();
		ClearIdentityMirror();
		Detail = TEXT("EraseAndStop(): consent is none, identifiers deleted, unsent events dropped. The consent change is still sent to the backend.");
		return EAudienceLogKind::Ok;
	});
}

void UAudienceSamplePanel::OnGetStatus()
{
	Act(Labels::GetStatus, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		FImmutableAudienceStatus Status;
		if (!Calls.GetStatus(Status))
		{
			return EAudienceLogKind::Err;
		}
		Detail = FString::Printf(TEXT("GetStatus(): initialized=%s consent=%s queuedOnDisk=%d consentSyncsPending=%d warnings=%d"), Status.bInitialized ? TEXT("true") : TEXT("false"),
			*ConsentName(Status.Consent), Status.QueuedOnDisk, Status.ConsentSyncsPending, Status.Warnings.Num());
		for (const FString& Warning : Status.Warnings)
		{
			Detail += TEXT("\n  warning: ") + Warning;
		}
		return EAudienceLogKind::Ok;
	});
}

void UAudienceSamplePanel::OnDeepLink()
{
	const FString Url = TextOf(Names::DeepLinkUrl);
	Act(Labels::DeepLink, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		const bool bOk = Calls.HandleDeepLink(Url);
		Detail = FString::Printf(TEXT("HandleDeepLink(): %s. Sends deep_link_opened with the allow-listed campaign parameters, or nothing when there are none."), *Url);
		if (!bOk && Calls.GetRouteError().IsEmpty())
		{
			Detail += TEXT(" The SDK returned false: it rejected the URL. See the sdk lines.");
		}
		return bOk ? EAudienceLogKind::Ok : EAudienceLogKind::Err;
	});
}

void UAudienceSamplePanel::OnPointAtUrl(bool bBad)
{
	const TCHAR* Label = bBad ? Labels::BadUrl : Labels::RestoreUrl;
	const FString Key = TextOf(Names::PublishableKey);
	if (Key.IsEmpty())
	{
		AppendLog(Label, TEXT("Enter a publishable key in the Setup tab first."), EAudienceLogKind::Err);
		return;
	}
	EImmutableConsentLevel Consent = EImmutableConsentLevel::Anonymous;
	ConsentFromName(ChoiceOf(Names::InitialConsent), Consent);
	if (const UImmutableAudienceSubsystem* Sdk = GetSdk())
	{
		if (Sdk->IsInitialized())
		{
			Consent = Sdk->GetConsent();
		}
	}
	const FString Url = bBad ? FString(UnreachableUrl) : TextOf(Names::BaseUrl);

	Act(Label, [&](FAudienceSdkCalls& Calls, FString& Detail)
	{
		Calls.Shutdown();
		ApplySettings(Url);
		const bool bOk = Calls.InitWithKey(Key, Consent);
		Detail = FString::Printf(TEXT("Shutdown(), then InitWithKey() against %s with consent %s."), Url.IsEmpty() ? TEXT("the production URL") : *Url, *ConsentName(Consent));
		if (!bOk)
		{
			return EAudienceLogKind::Err;
		}
		ActiveBaseUrl = Url;
		Detail += bBad ? TEXT(" Events and consent changes cannot be delivered now. Send some, press Flush, and read the errors.")
					   : TEXT(" Events queued while offline, and any consent change, are sent now.");
		return bBad ? EAudienceLogKind::Warn : EAudienceLogKind::Ok;
	});
}

void UAudienceSamplePanel::OnCopyLog()
{
	TArray<FString> Lines;
	for (const FAudienceLogEntry& Entry : LogEntries)
	{
		Lines.Add(FString::Printf(TEXT("%s  %s  %s  %s"), *Entry.Time, Entry.Source == EAudienceLogSource::Sdk ? TEXT("sdk") : TEXT("app"), *Entry.Label, *Entry.Detail));
	}
	FPlatformApplicationMisc::ClipboardCopy(*FString::Join(Lines, TEXT("\n")));
}

void UAudienceSamplePanel::OnClearLog()
{
	LogEntries.Reset();
	if (UScrollBox* Log = FindNamed<UScrollBox>(Names::Log))
	{
		Log->ClearChildren();
	}
	SetStatusText(Names::LogCount, TEXT("0"));
}

void UAudienceSamplePanel::ClearIdentityMirror()
{
	MirrorTraits.Reset();
	MirrorAliases.Reset();
}

void UAudienceSamplePanel::HandleSdkError(EImmutableAudienceErrorCode Code, const FString& Message)
{
	AppendLog(Labels::OnError, FString::Printf(TEXT("%s: %s"), *ErrorName(Code), *Message), EAudienceLogKind::Err, EAudienceLogSource::Sdk);
}

// the log pane and the status bar

void UAudienceSamplePanel::AppendLog(const FString& Label, const FString& Detail, EAudienceLogKind Kind, EAudienceLogSource Source)
{
	// Trim first: Entry is a reference into the array, so nothing may remove from it after this.
	if (LogEntries.Num() >= MaxLogRows)
	{
		LogEntries.RemoveAt(0);
	}
	FAudienceLogEntry& Entry = LogEntries.AddDefaulted_GetRef();
	Entry.Time = FDateTime::Now().ToString(TEXT("%H:%M:%S"));
	Entry.Label = Label;
	Entry.Detail = Detail;
	Entry.Kind = Kind;
	Entry.Source = Source;
	// The same line in the engine log, so a run without a screen can still be read.
	UE_LOG(LogAudienceSample, Log, TEXT("%s %s"), *Label, *Detail);

	UScrollBox* Pane = FindNamed<UScrollBox>(Names::Log);
	if (!Pane)
	{
		return;
	}
	const FString Row = FString::Printf(TEXT("%s  %s  %s  %s"), *Entry.Time, Source == EAudienceLogSource::Sdk ? TEXT("sdk") : TEXT("app"), *Label, *Detail);
	UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), NAME_None);
	Text->SetText(FText::FromString(Row));
	Text->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 10));
	Text->SetColorAndOpacity(FSlateColor(KindColor(Kind, Source)));
	Text->SetAutoWrapText(true);
	Pane->AddChild(Text);
	if (Pane->GetChildrenCount() > MaxLogRows)
	{
		Pane->RemoveChildAt(0);
	}
	SetStatusText(Names::LogCount, FString::FromInt(LogEntries.Num()));
	bScrollPending = true;
}

bool UAudienceSamplePanel::Refresh(float)
{
	DrainLogTap();
	UpdateStatus();
	if (bScrollPending)
	{
		if (UScrollBox* Pane = FindNamed<UScrollBox>(Names::Log))
		{
			Pane->ScrollToEnd();
		}
		bScrollPending = false;
	}
	return true;
}

void UAudienceSamplePanel::DrainLogTap()
{
	if (!LogTap.IsValid())
	{
		return;
	}
	TArray<FAudienceSampleLogTap::FLine> Lines;
	LogTap->Drain(Lines);
	for (const FAudienceSampleLogTap::FLine& Line : Lines)
	{
		const EAudienceLogKind Kind = Line.Verbosity <= ELogVerbosity::Error ? EAudienceLogKind::Err
			: Line.Verbosity == ELogVerbosity::Warning ? EAudienceLogKind::Warn
			: EAudienceLogKind::Info;
		AppendLog(Labels::Sdk, FString::Printf(TEXT("%s: %s"), *Line.Category.ToString(), *Line.Text), Kind, EAudienceLogSource::Sdk);
	}
}

void UAudienceSamplePanel::SetStatusText(const TCHAR* Name, const FString& Value)
{
	if (UTextBlock* Block = FindNamed<UTextBlock>(Name))
	{
		if (!Block->GetText().ToString().Equals(Value))
		{
			Block->SetText(FText::FromString(Value));
		}
	}
}

void UAudienceSamplePanel::UpdateStatus()
{
	const UImmutableAudienceSubsystem* Sdk = GetSdk();
	const FString Empty = Names::StatusEmptyText;
	const bool bRunning = Sdk && Sdk->IsInitialized();

	SetStatusText(Names::StatusInitialized, !Sdk ? FString(TEXT("no subsystem")) : bRunning ? FString(TEXT("yes")) : FString(TEXT("no")));
	SetStatusText(Names::StatusEndpoint, !bRunning ? Empty : ActiveBaseUrl.IsEmpty() ? FString(TEXT("production")) : ActiveBaseUrl);
	if (!bRunning)
	{
		for (const TCHAR* Name : { Names::StatusConsent, Names::StatusUser, Names::StatusSession, Names::StatusQueue, Names::IdentityUserId, Names::IdentityIdentityType })
		{
			SetStatusText(Name, Empty);
		}
	}
	else
	{
		const FImmutableAudienceStatus Status = Sdk->GetStatus();
		const FString UserId = Sdk->GetUserId();
		const FString SessionId = Sdk->GetSessionId();
		EImmutableIdentityType Type = EImmutableIdentityType::Custom;
		const FString TypeName = Sdk->GetCurrentIdentityType(Type) ? IdentityName(Type) : Empty;

		SetStatusText(Names::StatusConsent, ConsentName(Sdk->GetConsent()));
		SetStatusText(Names::StatusUser, UserId.IsEmpty() ? Empty : UserId);
		SetStatusText(Names::StatusSession, SessionId.IsEmpty() ? Empty : SessionId);
		SetStatusText(Names::StatusQueue, FString::Printf(TEXT("%d on disk, %d consent syncs pending"), Status.QueuedOnDisk, Status.ConsentSyncsPending));
		SetStatusText(Names::IdentityUserId, UserId.IsEmpty() ? Empty : UserId);
		SetStatusText(Names::IdentityIdentityType, TypeName);
	}
	SetStatusText(Names::IdentityTraitsState, MirrorTraits.IsEmpty() ? Empty : MirrorTraits);
	SetStatusText(Names::IdentityAliases, MirrorAliases.Num() == 0 ? Empty : FString::Join(MirrorAliases, TEXT("\n")));
}
