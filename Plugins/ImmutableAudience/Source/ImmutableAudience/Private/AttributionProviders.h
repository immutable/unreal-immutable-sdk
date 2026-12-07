#pragma once

// Platform suppliers of raw attribution values. All consent rules live in the core (Attribution.h);
// these only read what the OS offers. Returns null on platforms with nothing to supply.
#include <memory>

#include "ImmutableAudienceCore/Attribution.h"

#include <functional>

namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution();

// iOS 14+: shows Apple's tracking prompt. Done(status) gets 0-3 on the main thread. Returns false (Done never runs)
// where there is no prompt. The SDK never calls this by itself.
bool RequestTrackingPrompt(std::function<void(int)> Done);
} // namespace ImmutableAudience
