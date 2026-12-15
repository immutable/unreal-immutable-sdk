#include "AudienceSampleE2E.h"

#include "AudienceSampleCalls.h"

#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "ImmutableAudienceSettings.h"
#include "ImmutableAudienceSubsystem.h"
#include "Misc/DateTime.h"
#include "Misc/OutputDeviceRedirector.h"

#include <cstdio>
#include <cstdlib>

DEFINE_LOG_CATEGORY_STATIC(LogAudienceE2E, Log, All);

namespace
{
constexpr double TimeoutSeconds = 120.0;
const TCHAR* const TestKeyPrefix = TEXT("pk_imapik-test-");
// The only backend a test key belongs to. The SDK's own default is production.
const TCHAR* const DevBaseUrl = TEXT("https://api.dev.immutable.com");

// Only a forced exit keeps the status: Windows hands it to TerminateProcess, and Mac's RequestExitWithStatus ignores it.
void EndProcess(int32 Code)
{
	GLog->Flush();
#if PLATFORM_WINDOWS
	FPlatformMisc::RequestExitWithStatus(true, static_cast<uint8>(Code));
#else
	std::fflush(stdout);
	std::_Exit(Code);
#endif
}

// One log line: the key is masked first, because cutting a message inside the key would leave a part nothing else masks.
FString OneLine(const FString& Text, const FString& Key)
{
	FString Result = Key.IsEmpty() ? Text : Text.Replace(*Key, TEXT("***"));
	return Result.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" ")).Left(300);
}
}  // namespace

void UAudienceSampleE2E::Start(UGameInstance& InGameInstance, const FAudienceSampleOptions& InOptions)
{
	GameInstance = &InGameInstance;
	Options = InOptions;
	RunStamp = FString::Printf(TEXT("%lld"), FDateTime::UtcNow().GetTicks());
	Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	StartHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudienceSampleE2E::WaitForWorld), 0.1f);
	DeadlineHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudienceSampleE2E::CheckDeadline), 1.0f);
}

void UAudienceSampleE2E::BeginDestroy()
{
	FTSTicker::GetCoreTicker().RemoveTicker(StartHandle);
	FTSTicker::GetCoreTicker().RemoveTicker(DeadlineHandle);
	Super::BeginDestroy();
}

UImmutableAudienceSubsystem* UAudienceSampleE2E::GetSdk() const
{
	return GameInstance.IsValid() ? GameInstance->GetSubsystem<UImmutableAudienceSubsystem>() : nullptr;
}

bool UAudienceSampleE2E::WaitForWorld(float)
{
	const UWorld* World = GameInstance.IsValid() ? GameInstance->GetWorld() : nullptr;
	if (!World || !World->HasBegunPlay())
	{
		return true;
	}
	if (CheckConfig())
	{
		RunPass(false);
	}
	else
	{
		Finish();
	}
	return false;
}

bool UAudienceSampleE2E::StartBlueprintPass(float)
{
	if (!bFinished)
	{
		RunPass(true);
	}
	return false;
}

bool UAudienceSampleE2E::CheckDeadline(float)
{
	if (bFinished)
	{
		return false;
	}
	if (FPlatformTime::Seconds() < Deadline)
	{
		return true;
	}
	Step(TEXT("timeout"), false, FString::Printf(TEXT("no result after %d seconds"), static_cast<int32>(TimeoutSeconds)));
	Finish();
	return false;
}

// The run sends real events, so it refuses to start without a test key, test mode and exactly the dev backend.
bool UAudienceSampleE2E::CheckConfig()
{
	FString Problem;
	if (Options.PublishableKey.IsEmpty())
	{
		Problem = TEXT("no key: set AUDIENCE_TEST_PUBLISHABLE_KEY");
	}
	else if (!Options.PublishableKey.StartsWith(TestKeyPrefix))
	{
		Problem = TEXT("the key is not a test key (pk_imapik-test-...)");
	}
	else if (!Options.bTestMode)
	{
		Problem = TEXT("test mode is off");
	}
	else if (!Options.BaseUrl.Equals(DevBaseUrl, ESearchCase::CaseSensitive))
	{
		Problem = FString::Printf(TEXT("the base URL must be exactly %s (pass -AudienceBaseUrl=), not '%s'"), DevBaseUrl, *Options.BaseUrl);
	}
	const bool bOk = Problem.IsEmpty();
	Step(TEXT("config"), bOk, bOk ? FString::Printf(TEXT("baseUrl=%s testMode=true"), *Options.BaseUrl) : Problem);
	if (bOk)
	{
		UImmutableAudienceSettings* Settings = GetMutableDefault<UImmutableAudienceSettings>();
		Settings->BaseUrl = Options.BaseUrl;
		Settings->bTestMode = true;
	}
	return bOk;
}

void UAudienceSampleE2E::RunPass(bool bBlueprint)
{
	bBlueprintPass = bBlueprint;
	StepPrefix = bBlueprint ? TEXT("bp.") : TEXT("cpp.");
	SdkErrors = 0;

	UImmutableAudienceSubsystem* Sdk = GetSdk();
	if (!Sdk)
	{
		Step(TEXT("init"), false, TEXT("the Audience subsystem was not created"));
		Finish();
		return;
	}
	Sdk->OnError.RemoveAll(this);
	Sdk->OnError.AddDynamic(this, &UAudienceSampleE2E::HandleSdkError);

	FAudienceSdkCalls Calls(*Sdk, bBlueprint);
	// Calls that return nothing report true once made, so those steps also check the state they should have changed.
	const auto Check = [&](const TCHAR* Name, bool bOk, const TCHAR* Detail)
	{
		Step(Name, bOk, bOk ? FString() : Calls.GetRouteError().IsEmpty() ? FString(Detail) : Calls.GetRouteError());
	};
	const auto Consent = [&](const TCHAR* Name, EImmutableConsentLevel Level)
	{
		Check(Name, Calls.SetConsent(Level) && Sdk->GetConsent() == Level, TEXT("the consent level did not change"));
	};

	// The SDK copies this value into its configuration when it starts and builds every request address from it.
	const FString SendsTo = GetDefault<UImmutableAudienceSettings>()->BaseUrl;
	const bool bAddressOk = SendsTo.Equals(DevBaseUrl, ESearchCase::CaseSensitive);
	Step(TEXT("base_url"), bAddressOk, FString::Printf(TEXT("the SDK sends to %s"), *SendsTo));
	if (!bAddressOk)
	{
		Finish();
		return;
	}

	const bool bStarted = Calls.InitWithKey(Options.PublishableKey, EImmutableConsentLevel::Anonymous) && Sdk->IsInitialized();
	Check(TEXT("init"), bStarted, TEXT("the SDK did not start"));
	if (!bStarted)
	{
		Finish();
		return;
	}
	// The second pass starts from the consent the first one saved, so this states the level the next steps expect.
	Consent(TEXT("consent_anonymous"), EImmutableConsentLevel::Anonymous);

	// Ties this run's events to its CI cell, as the Unity sample's marker event does.
	TMap<FString, FString> Marker;
	Marker.Add(TEXT("source"), TEXT("ci"));
	const auto AddFromEnvironment = [&Marker](const TCHAR* Key, const TCHAR* Variable)
	{
		const FString Value = FPlatformMisc::GetEnvironmentVariable(Variable);
		if (!Value.IsEmpty())
		{
			Marker.Add(Key, Value);
		}
	};
	AddFromEnvironment(TEXT("ciRunId"), TEXT("AUDIENCE_TEST_RUN_ID"));
	AddFromEnvironment(TEXT("ciCellId"), TEXT("AUDIENCE_TEST_CELL_ID"));
	Check(TEXT("track"), Calls.Track(TEXT("audience_ci_test_marker"), Marker), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_json"), Calls.TrackJson(TEXT("e2e_custom"), TEXT("{\"count\":42,\"won\":true,\"label\":\"hello\"}")), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_purchase"), Calls.TrackPurchase(TEXT("USD"), TEXT("9.99"), TEXT("sword_01"), TEXT("Sword"), 1, TEXT("e2e-") + RunStamp), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_progression"), Calls.TrackProgression(EImmutableProgressionStatus::Complete, TEXT("world_1"), TEXT("level_3"), TEXT(""), 1200, 42.5f), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_resource"), Calls.TrackResource(EImmutableResourceFlow::Sink, TEXT("gold"), 10.f, TEXT("consumable"), TEXT("potion_small")), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_achievement_unlocked"), Calls.TrackAchievementUnlocked(TEXT("first_win"), TEXT("First Win"), EImmutableAchievementType::Progression), TEXT("the SDK rejected the arguments"));
	Check(TEXT("track_milestone_reached"), Calls.TrackMilestoneReached(TEXT("level_10")), TEXT("the SDK rejected the arguments"));

	Consent(TEXT("consent_full"), EImmutableConsentLevel::Full);
	const FString UserId = TEXT("e2e-user-") + RunStamp;
	TMap<FString, FString> Traits;
	Traits.Add(TEXT("plan"), TEXT("e2e"));
	// The SDK ignores Identify below Full consent without saying so, so the user id is the proof it took.
	Check(TEXT("identify"), Calls.Identify(UserId, EImmutableIdentityType::Custom, Traits) && Sdk->GetUserId() == UserId, TEXT("the SDK did not accept the id"));
	Check(TEXT("alias"), Calls.Alias(TEXT("e2e-anon-") + RunStamp, EImmutableIdentityType::Custom, UserId, EImmutableIdentityType::Custom), TEXT("the SDK rejected the ids"));

	if (!Calls.FlushAsync(*this, GET_FUNCTION_NAME_CHECKED(UAudienceSampleE2E, HandleFlushComplete)))
	{
		Check(TEXT("flush"), false, TEXT("the flush was not requested"));
		Finish();
	}
}

void UAudienceSampleE2E::HandleFlushComplete(bool bSuccess, const FString& Error)
{
	if (bFinished)
	{
		return;
	}
	Step(TEXT("flush"), bSuccess, bSuccess ? FString(TEXT("every queued event was sent")) : Error);
	Step(TEXT("no_sdk_errors"), SdkErrors == 0, FString::Printf(TEXT("%d reported through OnError"), SdkErrors));
	if (UImmutableAudienceSubsystem* Sdk = GetSdk())
	{
		FAudienceSdkCalls Calls(*Sdk, bBlueprintPass);
		const bool bStopped = Calls.Shutdown() && !Sdk->IsInitialized();
		Step(TEXT("shutdown"), bStopped, bStopped ? FString() : FString(TEXT("the SDK is still running")));
	}
	if (bBlueprintPass)
	{
		Finish();
		return;
	}
	// Not from inside this callback: the second pass starts the SDK again.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudienceSampleE2E::StartBlueprintPass));
}

void UAudienceSampleE2E::HandleSdkError(EImmutableAudienceErrorCode Code, const FString& Message)
{
	++SdkErrors;
	UE_LOG(LogAudienceE2E, Display, TEXT("AUDIENCE_E2E sdk_error code=%d message=%s"), static_cast<int32>(Code), *OneLine(Message, Options.PublishableKey));
}

void UAudienceSampleE2E::Step(const FString& Name, bool bOk, const FString& Detail)
{
	++StepCount;
	FailCount += bOk ? 0 : 1;
	UE_LOG(LogAudienceE2E, Display, TEXT("AUDIENCE_E2E step=%s%s result=%s detail=%s"), *StepPrefix, *Name, bOk ? TEXT("pass") : TEXT("fail"), *OneLine(Detail, Options.PublishableKey));
}

void UAudienceSampleE2E::Finish()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	if (UImmutableAudienceSubsystem* Sdk = GetSdk())
	{
		Sdk->OnError.RemoveAll(this);
		Sdk->Shutdown();
	}
	UE_LOG(LogAudienceE2E, Display, TEXT("AUDIENCE_E2E summary result=%s steps=%d failed=%d"), FailCount == 0 ? TEXT("pass") : TEXT("fail"), StepCount, FailCount);
	EndProcess(FailCount == 0 ? 0 : 1);
}
