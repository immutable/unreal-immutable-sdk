#include "AttributionProviders.h"

#include "CoreMinimal.h"

// No provider here: Apple platforms (AppleAttribution.mm) and Android define their own.
#if !PLATFORM_APPLE && !PLATFORM_ANDROID
namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution() { return nullptr; }
bool RequestTrackingPrompt(std::function<void(int)>) { return false; }
} // namespace ImmutableAudience
#endif
