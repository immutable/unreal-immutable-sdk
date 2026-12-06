// iOS attribution: ATT status, IDFA and SKAdNetwork. Engine-free so it compiles on its own.
#include "AttributionProviders.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>

#if TARGET_OS_IOS
#import <AdSupport/AdSupport.h>
#import <AppTrackingTransparency/AppTrackingTransparency.h>
#import <StoreKit/StoreKit.h>
#endif

namespace ImmutableAudience
{
namespace
{
using namespace imtbl::audience;

class FAppleAttribution final : public IAttributionProvider
{
public:
	int AttStatus() override
	{
#if TARGET_OS_IOS
		if (@available(iOS 14, *))
		{
			// notDetermined 0, restricted 1, denied 2, authorized 3: the values the core and the pipeline use.
			return static_cast<int>(ATTrackingManager.trackingAuthorizationStatus);
		}
#endif
		return -1;
	}

	std::optional<std::string> Idfa() override
	{
#if TARGET_OS_IOS
		NSString* Id = ASIdentifierManager.sharedManager.advertisingIdentifier.UUIDString;
		// Apple returns all zeros when tracking is not allowed.
		if (Id.length > 0 && ![Id isEqualToString:@"00000000-0000-0000-0000-000000000000"])
		{
			return std::string(Id.UTF8String);
		}
#endif
		return std::nullopt;
	}

	std::optional<GaidInfo> CachedGaid() override { return std::nullopt; }
	std::optional<std::string> InstallReferrer() override { return std::nullopt; }

	bool RegisterSkan() override
	{
#if TARGET_OS_IOS
		if (@available(iOS 16.1, *))
		{
			[SKAdNetwork updatePostbackConversionValue:0 completionHandler:nil];
			return true;
		}
		if (@available(iOS 14, *))
		{
			[SKAdNetwork registerAppForAdNetworkAttribution];
			return true;
		}
#endif
		return false;
	}

	bool UpdateSkan(int Fine, SkanCoarse Coarse, bool LockWindow) override
	{
#if TARGET_OS_IOS
		if (@available(iOS 16.1, *))
		{
			NSString* CoarseValue = nil;
			switch (Coarse)
			{
			case SkanCoarse::kLow: CoarseValue = SKAdNetworkCoarseConversionValueLow; break;
			case SkanCoarse::kMedium: CoarseValue = SKAdNetworkCoarseConversionValueMedium; break;
			case SkanCoarse::kHigh: CoarseValue = SKAdNetworkCoarseConversionValueHigh; break;
			default: break;
			}
			void (^Done)(NSError*) = ^(NSError* Error) {
				if (Error != nil) { NSLog(@"ImmutableAudience: SKAdNetwork update failed: %@", Error.localizedDescription); }
			};
			if (CoarseValue != nil)
			{
				[SKAdNetwork updatePostbackConversionValue:Fine coarseValue:CoarseValue lockWindow:LockWindow completionHandler:Done];
			}
			else
			{
				[SKAdNetwork updatePostbackConversionValue:Fine completionHandler:Done];
			}
			return true;
		}
		if (@available(iOS 14, *))
		{
			[SKAdNetwork updateConversionValue:Fine];  // iOS 14 to 16.0: fine value only
			return true;
		}
#endif
		return false;
	}

	void ClearAdIds() override {}
};
} // namespace

#if TARGET_OS_IOS
std::unique_ptr<IAttributionProvider> MakePlatformAttribution() { return std::make_unique<FAppleAttribution>(); }

bool RequestTrackingPrompt(std::function<void(int)> Done)
{
	if (@available(iOS 14, *))
	{
		[ATTrackingManager requestTrackingAuthorizationWithCompletionHandler:^(ATTrackingManagerAuthorizationStatus Status) {
			dispatch_async(dispatch_get_main_queue(), ^{ Done(static_cast<int>(Status)); });
		}];
		return true;
	}
	return false;
}
#else
// macOS has no ATT or SKAdNetwork flow worth reporting; the desktop story is separate.
std::unique_ptr<IAttributionProvider> MakePlatformAttribution() { return nullptr; }
bool RequestTrackingPrompt(std::function<void(int)>) { return false; }
#endif
} // namespace ImmutableAudience
