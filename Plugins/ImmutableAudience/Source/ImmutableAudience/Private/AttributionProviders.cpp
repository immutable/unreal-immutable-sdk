#include "AttributionProviders.h"

#include "CoreMinimal.h"

// No provider here: Android defines its own (AndroidAttribution.cpp).
#if !PLATFORM_ANDROID
namespace ImmutableAudience
{
std::unique_ptr<imtbl::audience::IAttributionProvider> MakePlatformAttribution() { return nullptr; }
std::unique_ptr<imtbl::audience::IAdIdStore> MakePlatformAdIdStore() { return nullptr; }
} // namespace ImmutableAudience
#endif
