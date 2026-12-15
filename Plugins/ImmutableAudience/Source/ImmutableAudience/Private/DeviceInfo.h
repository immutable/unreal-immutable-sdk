#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceCore/Value.h"

namespace ImmutableAudience
{
/**
 * Fills the device data: context.{userAgent, timezone, locale, screen} and the device properties of game_launch.
 * Strings are cut to 256 characters and empty values are left out. Only reads the machine; whether anything is sent is
 * decided by consent in the core.
 */
void CollectDeviceContext(imtbl::audience::Value& Context, imtbl::audience::Value& LaunchProperties);
} // namespace ImmutableAudience
