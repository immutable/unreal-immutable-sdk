#include "DeviceInfo.h"

#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformDriver.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/App.h"
#include "CoreGlobals.h"
#include "Misc/EngineVersion.h"
#include "UnrealPorts.h"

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
} // namespace

void CollectDeviceContext(core::Value& Context, core::Value& Launch)
{
	// ---- context ----
	FString OsLabel, OsSubVersion;
	FPlatformMisc::GetOSVersions(OsLabel, OsSubVersion);
	SetText(Context, "userAgent", FString::Printf(TEXT("%s (%s)"), *OsLabel, *FPlatformMisc::GetOSVersion()));
	SetText(Context, "timezone", FPlatformMisc::GetTimeZoneId());  // the engine's zone id; empty where unknown
	SetText(Context, "locale", FInternationalization::Get().GetCurrentCulture()->GetName());  // e.g. en-US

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
	SetText(Launch, "device_model", FPlatformMisc::GetDeviceMakeAndModel());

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
