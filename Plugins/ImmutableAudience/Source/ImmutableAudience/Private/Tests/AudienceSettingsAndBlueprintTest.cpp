// In-engine checks of what the core tests cannot see: the settings defaults and their mapping to the core, the test
// traffic rule and the Blueprint surface.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudienceSettingsMapping.h"
#include "ImmutableAudienceSettings.h"
#include "ImmutableAudienceSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

using namespace ImmutableAudience;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceMobileAttributionDefaultTest, "Immutable.Audience.Settings.MobileAttributionOffByDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceMobileAttributionDefaultTest::RunTest(const FString&)
{
	// The setting sends the advertising ID, so a game must switch it on itself.
	TestFalse(TEXT("mobile attribution is off"), GetDefault<UImmutableAudienceSettings>()->bEnableMobileAttribution);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceSettingsDefaultsTest, "Immutable.Audience.Settings.AutomaticEventDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceSettingsDefaultsTest::RunTest(const FString&)
{
	const UImmutableAudienceSettings* Settings = GetDefault<UImmutableAudienceSettings>();
	TestTrue(TEXT("level events on"), Settings->bTrackLevelEvents);
	TestEqual(TEXT("level events cap"), Settings->LevelEventsMaxPerSession, 50);
	TestFalse(TEXT("button clicks off"), Settings->bTrackButtonClicks);
	TestEqual(TEXT("button clicks cap"), Settings->ButtonClicksMaxPerSession, 50);
	TestTrue(TEXT("first launch on"), Settings->bTrackFirstLaunch);
	TestEqual(TEXT("first launch cap"), Settings->FirstLaunchMaxPerSession, 1);
	TestTrue(TEXT("app updated on"), Settings->bTrackAppUpdated);
	TestEqual(TEXT("app updated cap"), Settings->AppUpdatedMaxPerSession, 1);
	TestTrue(TEXT("enable in editor on"), Settings->bEnableInEditor);
	for (const double Rate : {Settings->LevelEventsSampleRate, Settings->ButtonClicksSampleRate, Settings->FirstLaunchSampleRate, Settings->AppUpdatedSampleRate})
	{
		TestEqual(TEXT("every session is sampled"), Rate, 1.0);
	}

	// The same defaults, as the core receives them.
	const imtbl::audience::AutocaptureConfig Mapped = AutocaptureFromSettings(*Settings);
	const imtbl::audience::AutocaptureConfig Core;
	TestEqual(TEXT("mapped level events switch"), Mapped.scenes.enabled, Core.scenes.enabled);
	TestEqual(TEXT("mapped level events cap"), Mapped.scenes.max_events_per_session, Core.scenes.max_events_per_session);
	TestEqual(TEXT("mapped button clicks switch"), Mapped.button_clicks.enabled, Core.button_clicks.enabled);
	TestEqual(TEXT("mapped first launch cap"), Mapped.first_launch.max_events_per_session, Core.first_launch.max_events_per_session);
	TestEqual(TEXT("mapped app updated cap"), Mapped.app_updated.max_events_per_session, Core.app_updated.max_events_per_session);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceSettingsMappingTest, "Immutable.Audience.Settings.EveryGroupReachesTheCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceSettingsMappingTest::RunTest(const FString&)
{
	UImmutableAudienceSettings* Settings = NewObject<UImmutableAudienceSettings>(GetTransientPackage());
	Settings->bTrackFirstLaunch = false;
	Settings->FirstLaunchMaxPerSession = 2;
	Settings->FirstLaunchSampleRate = 0.1;
	Settings->bTrackAppUpdated = true;
	Settings->AppUpdatedMaxPerSession = 3;
	Settings->AppUpdatedSampleRate = 0.2;
	Settings->bTrackLevelEvents = false;
	Settings->LevelEventsMaxPerSession = 4;
	Settings->LevelEventsSampleRate = 0.3;
	Settings->bTrackButtonClicks = true;
	Settings->ButtonClicksMaxPerSession = 5;
	Settings->ButtonClicksSampleRate = 0.4;

	const imtbl::audience::AutocaptureConfig Out = AutocaptureFromSettings(*Settings);
	TestFalse(TEXT("first launch switch"), Out.first_launch.enabled);
	TestEqual(TEXT("first launch cap"), Out.first_launch.max_events_per_session, 2);
	TestEqual(TEXT("first launch rate"), Out.first_launch.session_sample_rate, 0.1);
	TestTrue(TEXT("app updated switch"), Out.app_updated.enabled);
	TestEqual(TEXT("app updated cap"), Out.app_updated.max_events_per_session, 3);
	TestEqual(TEXT("app updated rate"), Out.app_updated.session_sample_rate, 0.2);
	TestFalse(TEXT("level events switch"), Out.scenes.enabled);
	TestEqual(TEXT("level events cap"), Out.scenes.max_events_per_session, 4);
	TestEqual(TEXT("level events rate"), Out.scenes.session_sample_rate, 0.3);
	TestTrue(TEXT("button clicks switch"), Out.button_clicks.enabled);
	TestEqual(TEXT("button clicks cap"), Out.button_clicks.max_events_per_session, 5);
	TestEqual(TEXT("button clicks rate"), Out.button_clicks.session_sample_rate, 0.4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceTestTrafficTest, "Immutable.Audience.Settings.EditorRunsAreTestTraffic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceTestTrafficTest::RunTest(const FString&)
{
	TestFalse(TEXT("a packaged game with Test Mode off"), IsTestTraffic(false, false));
	TestTrue(TEXT("Test Mode on"), IsTestTraffic(true, false));
	TestTrue(TEXT("the editor"), IsTestTraffic(false, true));
	TestTrue(TEXT("both"), IsTestTraffic(true, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceBlueprintSurfaceTest, "Immutable.Audience.Blueprint.ExposesShutdownFlushUserQueueSizeAndAchievementType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceBlueprintSurfaceTest::RunTest(const FString&)
{
	const UClass* Class = UImmutableAudienceSubsystem::StaticClass();
	for (const TCHAR* Name : {TEXT("Shutdown"), TEXT("FlushAsync"), TEXT("GetAnonymousId"), TEXT("GetDeviceId"), TEXT("GetUserId"), TEXT("GetCurrentIdentityType"), TEXT("GetQueueSize"), TEXT("TrackAchievementUnlocked")})
	{
		const UFunction* Function = Class->FindFunctionByName(FName(Name));
		TestNotNull(FString::Printf(TEXT("%s exists"), Name), Function);
		if (Function)
		{
			TestTrue(FString::Printf(TEXT("%s is Blueprint callable"), Name), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
	}
	if (const UFunction* Achievement = Class->FindFunctionByName(FName(TEXT("TrackAchievementUnlocked"))))
	{
		TestNotNull(TEXT("achievement type pin"), FindFProperty<FProperty>(Achievement, TEXT("AchievementType")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceBlueprintNumbersTest, "Immutable.Audience.Blueprint.AmountAndDurationAreDoubles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceBlueprintNumbersTest::RunTest(const FString&)
{
	// A float parameter would send 9.99 as 9.989999771118164.
	const UClass* Class = UImmutableAudienceSubsystem::StaticClass();
	const UFunction* Resource = Class->FindFunctionByName(FName(TEXT("TrackResource")));
	const UFunction* Progression = Class->FindFunctionByName(FName(TEXT("TrackProgression")));
	TestNotNull(TEXT("TrackResource exists"), Resource);
	TestNotNull(TEXT("TrackProgression exists"), Progression);
	if (Resource)
	{
		TestTrue(TEXT("Amount is a double"), CastField<FDoubleProperty>(FindFProperty<FProperty>(Resource, TEXT("Amount"))) != nullptr);
	}
	if (Progression)
	{
		TestTrue(TEXT("DurationSec is a double"), CastField<FDoubleProperty>(FindFProperty<FProperty>(Progression, TEXT("DurationSec"))) != nullptr);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
