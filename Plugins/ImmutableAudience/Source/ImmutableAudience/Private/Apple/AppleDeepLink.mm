// iOS: links that open the app, through the engine's FIOSCoreDelegates::OnOpenURL. Engine types are used, so this
// only builds in an engine. Caveat: on engine versions that use the scene lifecycle, warm links may arrive through
// scene:openURLContexts: instead and never reach this delegate (the Singular Unreal guide works around it that way).
#include "CoreMinimal.h"

#if PLATFORM_IOS
#import <UIKit/UIKit.h>
#include "IOS/IOSAppDelegate.h"
#include "Misc/CoreDelegates.h"

namespace ImmutableAudience
{
namespace
{
TFunction<void(const FString&)> GSink;
FDelegateHandle GHandle;

// A static function: the delegate cannot be bound to an instance method on some engine versions.
void OnOpenUrl(UIApplication*, NSURL* Url, NSString*)
{
	if (GSink && Url)
	{
		GSink(FString(Url.absoluteString));
	}
}
} // namespace

void BindIosOpenUrl(TFunction<void(const FString&)> OnUrl)
{
	GSink = MoveTemp(OnUrl);
	if (!GHandle.IsValid())
	{
		GHandle = FIOSCoreDelegates::OnOpenURL.AddStatic(&OnOpenUrl);
	}
}

void UnbindIosOpenUrl()
{
	if (GHandle.IsValid())
	{
		FIOSCoreDelegates::OnOpenURL.Remove(GHandle);
		GHandle.Reset();
	}
	GSink = nullptr;
}
} // namespace ImmutableAudience
#endif
