#pragma once

// Platform suppliers of raw attribution values. All consent rules live in the core (Attribution.h);
// these only read what the OS offers. Returns null on platforms with nothing to supply.
#include <memory>

#include "ImmutableAudienceCore/Attribution.h"

namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution();
} // namespace ImmutableAudience
