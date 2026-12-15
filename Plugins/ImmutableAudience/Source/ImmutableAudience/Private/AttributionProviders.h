#pragma once

// Platform suppliers of raw attribution values. The consent rules live in the core (Attribution.h).
#include <functional>
#include <memory>

#include "ImmutableAudienceCore/Attribution.h"

namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution();

// iOS 14+: shows Apple's tracking prompt. Done(status) gets 0-3 on the main thread. Returns false, and Done never
// runs, where there is no prompt.
bool RequestTrackingPrompt(std::function<void(int)> Done);
} // namespace ImmutableAudience
