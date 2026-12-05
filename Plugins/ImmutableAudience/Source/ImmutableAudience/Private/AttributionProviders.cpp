#include "AttributionProviders.h"

#include "CoreMinimal.h"

// Windows, Mac (see AppleAttribution.mm), Linux and consoles: no mobile attribution. Desktop and console
// attribution is a separate piece of work. iOS/Mac and Android define their own provider.
#if !PLATFORM_APPLE && !PLATFORM_ANDROID
namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution() { return nullptr; }
bool RequestTrackingPrompt(std::function<void(int)>) { return false; }
} // namespace ImmutableAudience
#endif
