#pragma once

// Platform suppliers of raw attribution values. The consent rules live in the core (Attribution.h).
#include <memory>

#include "ImmutableAudienceCore/Attribution.h"

namespace ImmutableAudience
{
/** The platform's advertising ID and install referrer source. Null where the platform has none (everything but Android). */
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution();

/** The platform's saved copy of those values, for deleting it. Null where nothing is cached. Needs no provider, so it works with attribution off. */
std::unique_ptr<imtbl::audience::IAdIdStore> MakePlatformAdIdStore();
} // namespace ImmutableAudience
