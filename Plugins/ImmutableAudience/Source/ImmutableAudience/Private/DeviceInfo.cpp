#include "DeviceInfo.h"

#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformDriver.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "ImmutableAudienceCore/DeviceModel.h"
#include "ImmutableAudienceCore/OperatingSystem.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/App.h"
#include "CoreGlobals.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "UnrealPorts.h"

#if PLATFORM_MAC || PLATFORM_LINUX
#include <unistd.h>
#endif
#if PLATFORM_MAC
#include <sys/sysctl.h>
#endif

#if PLATFORM_WINDOWS
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"

namespace
{
// The BIOS strings Unity's SystemInfo.deviceModel is made from.
FString BiosString(const TCHAR* Name)
{
	FString Value;
	FWindowsPlatformMisc::QueryRegKey(HKEY_LOCAL_MACHINE, TEXT("HARDWARE\\DESCRIPTION\\System\\BIOS"), Name, Value);
	return Value;
}
} // namespace

#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace core = imtbl::audience;

namespace ImmutableAudience
{
namespace
{
void SetText(core::Value& Object, const char* Key, const FString& Text)
{
	if (!Text.IsEmpty())
	{
		Object.Set(Key, ToStd(Text.Left(256)));
	}
}

// Unity's PlatformName.
FString PlatformName()
{
#if PLATFORM_WINDOWS
	return TEXT("Windows");
#elif PLATFORM_MAC
	return TEXT("macOS");
#elif PLATFORM_LINUX
	return TEXT("Linux");
#elif PLATFORM_IOS
	return TEXT("iOS");
#elif PLATFORM_ANDROID
	return TEXT("Android");
#else
	return FPlatformProperties::IniPlatformName();
#endif
}

// Unity's SystemInfo.operatingSystemFamily: iOS reports MacOSX and Android reports Linux there.
const TCHAR* OsFamily()
{
#if PLATFORM_WINDOWS
	return TEXT("Windows");
#elif PLATFORM_MAC || PLATFORM_IOS
	return TEXT("MacOSX");
#elif PLATFORM_LINUX || PLATFORM_ANDROID
	return TEXT("Linux");
#else
	return TEXT("Other");
#endif
}

core::OsReport ReadOperatingSystem()
{
	core::OsReport Os;
	FString Label, Unused;
	FPlatformMisc::GetOSVersions(Label, Unused);
	Os.label = ToStd(Label);
	Os.version = ToStd(FPlatformMisc::GetOSVersion());
#if PLATFORM_WINDOWS
	Os.kind = core::OsKind::kWindows;
#elif PLATFORM_MAC
	Os.kind = core::OsKind::kMac;
#elif PLATFORM_LINUX
	Os.kind = core::OsKind::kLinux;
#elif PLATFORM_IOS
	Os.kind = core::OsKind::kIos;
	// The engine's own device mappings key on this id ("iPad13,4").
	Os.is_ipad = FPlatformMisc::GetCPUBrand().StartsWith(TEXT("iPad"));
#elif PLATFORM_ANDROID
	Os.kind = core::OsKind::kAndroid;
#if USE_ANDROID_JNI
	Os.android_api_level = FPlatformMisc::GetAndroidBuildVersion();
#endif
	Os.android_build = ToStd(FPlatformMisc::GetDeviceBuildNumber());
#endif
	return Os;
}

// Unity's SystemInfo.deviceModel. The engine's GetDeviceMakeAndModel is the CPU ("GenuineIntel|Intel(R) Core(TM) i9-14900HX")
// on Windows, Mac and Linux, and `cpu` already says that.
FString ReadDeviceModel()
{
#if PLATFORM_WINDOWS
	return FromStd(core::WindowsDeviceModel(ToStd(BiosString(TEXT("SystemProductName"))), ToStd(BiosString(TEXT("SystemManufacturer")))));
#elif PLATFORM_MAC
	// The model identifier ("Mac14,2"), the same text Unity sends.
	char Model[128] = {};
	size_t Size = sizeof(Model);
	return sysctlbyname("hw.model", Model, &Size, nullptr, 0) == 0 ? FString(ANSI_TO_TCHAR(Model)) : FString();
#elif PLATFORM_IOS
	// The engine's CPU brand on iOS is the device id ("iPhone17,3"), the text Unity sends.
	return FPlatformMisc::GetCPUBrand();
#elif PLATFORM_ANDROID
	return FromStd(core::AndroidDeviceModel(ToStd(FPlatformMisc::GetDeviceMake()), ToStd(FPlatformMisc::GetDeviceModel())));
#else
	return FromStd(core::DeviceModelUnlessCpu(
		ToStd(FPlatformMisc::GetDeviceMakeAndModel()), ToStd(FPlatformMisc::GetCPUVendor()), ToStd(FPlatformMisc::GetCPUBrand())));
#endif
}

// GetTimeZoneId is empty on every platform and the engine has no accessor for the zone ICU settled on, but the pattern VV
// prints its id. On Mac ICU settles on an abbreviation ("AEST"), so there the zone comes from the /etc/localtime link.
FString LocalTimeZoneId()
{
	FString Zone = FText::AsDateTime(FDateTime::UtcNow(), TEXT("VV")).ToString();
#if PLATFORM_MAC || PLATFORM_LINUX
	if (core::UsableTimeZone(ToStd(Zone)).empty())
	{
		char Link[256] = {};
		const ssize_t Length = readlink("/etc/localtime", Link, sizeof(Link) - 1);
		if (Length > 0)
		{
			Zone = FromStd(core::TimeZoneFromLocaltimeLink(std::string(Link, static_cast<size_t>(Length))));
		}
	}
#endif
	return Zone;
}
} // namespace

void CollectDeviceContext(core::Value& Context, core::Value& Launch)
{
	// ---- context ----
	SetText(Context, "userAgent", FromStd(core::OperatingSystemText(ReadOperatingSystem())));
	SetText(Context, "timezone", FromStd(core::UsableTimeZone(ToStd(LocalTimeZoneId()))));
	// The OS regional setting. GetCurrentCulture is the language ("en"), and the current locale follows the game's own
	// language choice.
	SetText(Context, "locale", FInternationalization::Get().GetDefaultLocale()->GetName());

	FDisplayMetrics Display;
	FDisplayMetrics::RebuildDisplayMetrics(Display);
	if (Display.PrimaryDisplayWidth > 0 && Display.PrimaryDisplayHeight > 0)
	{
		SetText(Context, "screen", FString::Printf(TEXT("%dx%d"), Display.PrimaryDisplayWidth, Display.PrimaryDisplayHeight));
	}

	// ---- game_launch ----
	Launch.Set("platform", ToStd(PlatformName()));
	Launch.Set("is_editor", GIsEditor);
	SetText(Launch, "build_guid", FString(FApp::GetBuildVersion()));
	Launch.Set("engine_version", ToStd(FEngineVersion::Current().ToString(EVersionComponent::Patch)));
	Launch.Set("os_family", ToStd(FString(OsFamily())));
	SetText(Launch, "device_model", ReadDeviceModel());

	const FString GpuBrand = FPlatformMisc::GetPrimaryGPUBrand();
	SetText(Launch, "gpu", GpuBrand);
	SetText(Launch, "gpu_vendor", FPlatformMisc::GetGPUDriverInfo(GpuBrand).ProviderName);
	SetText(Launch, "cpu", FPlatformMisc::GetCPUBrand());
	Launch.Set("cpu_cores", static_cast<int>(FPlatformMisc::NumberOfCoresIncludingHyperthreads()));
	Launch.Set("ram_mb", static_cast<std::int64_t>(FPlatformMemory::GetConstants().TotalPhysical / (1024 * 1024)));

	// Unreal exposes a DPI scale factor, not DPI. Unity's baseline is 96 (163 on iOS, where screen_scale is 1x/2x/3x),
	// so both are derived from the scale. Approximate, and left out when the engine reports nothing.
	const float DpiScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(0.f, 0.f);
	if (DpiScale > 0.f)
	{
#if PLATFORM_IOS
		Launch.Set("screen_dpi", FMath::RoundToInt(163.f * DpiScale));
		Launch.Set("screen_scale", FMath::RoundToInt(DpiScale));
#else
		Launch.Set("screen_dpi", FMath::RoundToInt(96.f * DpiScale));
#endif
	}
}
} // namespace ImmutableAudience
