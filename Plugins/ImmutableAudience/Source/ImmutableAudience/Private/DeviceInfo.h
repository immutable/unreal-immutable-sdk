#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceCore/Value.h"

namespace ImmutableAudience
{
/**
 * Fills the device data Unity's DeviceCollector sends, under the same names: context.{userAgent, timezone, locale,
 * screen} and the game_launch properties (platform, is_editor, version, build_guid, os_family, device_model, gpu,
 * gpu_vendor, cpu, cpu_cores, ram_mb, screen_dpi, screen_scale). Strings are cut to 256 characters, empty values are
 * left out. "engine_version" stands in for Unity's "unity_version"; the backend reads neither. userAgent has the text of
 * Unity's SystemInfo.operatingSystem (the backend reads the OS from it), locale is the OS regional setting and timezone is
 * an IANA zone ID.
 * Only reads the machine; whether anything is sent is decided by consent in the core.
 */
void CollectDeviceContext(imtbl::audience::Value& Context, imtbl::audience::Value& LaunchProperties);
} // namespace ImmutableAudience
