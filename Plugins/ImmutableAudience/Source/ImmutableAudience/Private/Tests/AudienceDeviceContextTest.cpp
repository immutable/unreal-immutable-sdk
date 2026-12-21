// Prints what the engine returns for the device context, so a CI log shows the real values, and checks the shape of the
// operating system text, time zone, locale and device model.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeviceInfo.h"
#include "HAL/PlatformMisc.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/DateTime.h"
#include "UnrealPorts.h"

using namespace ImmutableAudience;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceDeviceContextTest, "Immutable.Audience.DeviceContext.HasTheExpectedShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceDeviceContextTest::RunTest(const FString&)
{
	imtbl::audience::Value Context = imtbl::audience::Value::MakeObject();
	imtbl::audience::Value Launch = imtbl::audience::Value::MakeObject();
	CollectDeviceContext(Context, Launch);
	auto Sent = [&Context](const char* Key)
	{
		const imtbl::audience::Value* Found = Context.Find(Key);
		const std::string* Text = Found ? Found->AsString() : nullptr;
		return Text ? FromStd(*Text) : FString();
	};
	const FString UserAgent = Sent("userAgent");
	const imtbl::audience::Value* ModelValue = Launch.Find("device_model");
	const FString DeviceModel = ModelValue && ModelValue->AsString() ? FromStd(*ModelValue->AsString()) : FString();

	FString OsLabel, OsSubVersion;
	FPlatformMisc::GetOSVersions(OsLabel, OsSubVersion);
	const FInternationalization& I18N = FInternationalization::Get();
	const FString Report = FString::Printf(
		TEXT("engine GetOSVersions=[%s] [%s] GetOSVersion=[%s] GetTimeZoneId=[%s] CurrentCulture=[%s] CurrentLocale=[%s] DefaultLocale=[%s] ICU zone VV=[%s] GetDeviceMakeAndModel=[%s]; sent userAgent=[%s] timezone=[%s] locale=[%s] device_model=[%s]"),
		*OsLabel, *OsSubVersion, *FPlatformMisc::GetOSVersion(), *FPlatformMisc::GetTimeZoneId(), *I18N.GetCurrentCulture()->GetName(),
		*I18N.GetCurrentLocale()->GetName(), *I18N.GetDefaultLocale()->GetName(),
		*FText::AsDateTime(FDateTime::UtcNow(), TEXT("VV")).ToString(), *FPlatformMisc::GetDeviceMakeAndModel(), *UserAgent, *Sent("timezone"),
		*Sent("locale"), *DeviceModel);
	UE_LOG(LogTemp, Display, TEXT("ImmutableAudience device context: %s"), *Report);
	AddInfo(Report);

#if PLATFORM_WINDOWS
	TestTrue(TEXT("Windows text is the name, then (10.0.build), then the architecture"),
		UserAgent.StartsWith(TEXT("Windows ")) && UserAgent.Contains(TEXT("  (10.0.")) && UserAgent.EndsWith(TEXT("bit")));
#elif PLATFORM_MAC
	TestTrue(TEXT("Mac text is Mac OS X and a version"), UserAgent.StartsWith(TEXT("Mac OS X ")) && UserAgent.Len() > 9 && FChar::IsDigit(UserAgent[9]));
#elif PLATFORM_LINUX
	if (!OsLabel.StartsWith(TEXT("Generic")))
	{
		TestEqual(TEXT("Linux text is the distro name"), UserAgent, OsLabel.TrimStartAndEnd());
	}
#endif
	TestFalse(TEXT("device_model is not the CPU text the engine returns"), DeviceModel.Equals(FPlatformMisc::GetDeviceMakeAndModel()));
#if PLATFORM_WINDOWS || PLATFORM_MAC
	TestFalse(TEXT("device_model is sent"), DeviceModel.IsEmpty());
	TestTrue(TEXT("the time zone is an ID such as Australia/Sydney"), Sent("timezone").Contains(TEXT("/")));
	TestFalse(TEXT("the locale is sent"), Sent("locale").IsEmpty());
#endif
	return true;
}

#if PLATFORM_LINUX
// The machine's DMI text is unknown here (a virtual machine reports a placeholder), so only its shape is checked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceLinuxDeviceModelTest, "Immutable.Audience.DeviceContext.LinuxModelIsAbsentOrOneCleanLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FAudienceLinuxDeviceModelTest::RunTest(const FString&)
{
	imtbl::audience::Value Context = imtbl::audience::Value::MakeObject();
	imtbl::audience::Value Launch = imtbl::audience::Value::MakeObject();
	CollectDeviceContext(Context, Launch);
	const imtbl::audience::Value* ModelValue = Launch.Find("device_model");
	if (!ModelValue)
	{
		return true;
	}
	const std::string* Text = ModelValue->AsString();
	if (!Text)
	{
		AddError(TEXT("device_model is not text"));
		return true;
	}
	const FString DeviceModel = FromStd(*Text);
	TestEqual(TEXT("device_model has no leading or trailing whitespace"), DeviceModel, DeviceModel.TrimStartAndEnd());
	TestFalse(TEXT("device_model has no line break"), DeviceModel.Contains(TEXT("\n")) || DeviceModel.Contains(TEXT("\r")));
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
