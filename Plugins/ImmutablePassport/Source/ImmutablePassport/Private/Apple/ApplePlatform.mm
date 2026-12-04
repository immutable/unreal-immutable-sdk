#include "UnrealPorts.h"

#if PLATFORM_APPLE
#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#import <AuthenticationServices/AuthenticationServices.h>
#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif

// Supplies the window the system sign-in sheet attaches to.
@interface ImmutablePassportAnchor : NSObject <ASWebAuthenticationPresentationContextProviding>
@end
@implementation ImmutablePassportAnchor
- (ASPresentationAnchor)presentationAnchorForWebAuthenticationSession:(ASWebAuthenticationSession*)session
{
#if TARGET_OS_IOS
	for (UIScene* Scene in UIApplication.sharedApplication.connectedScenes)
	{
		if ([Scene isKindOfClass:UIWindowScene.class] && Scene.activationState == UISceneActivationStateForegroundActive)
		{
			for (UIWindow* Window in ((UIWindowScene*)Scene).windows)
			{
				if (Window.isKeyWindow)
				{
					return Window;
				}
			}
		}
	}
	return nil;
#else
	return NSApp.keyWindow ?: NSApp.windows.firstObject;
#endif
}
@end

namespace ImmutablePassportPlatform
{
namespace
{
NSString* const kService = @"com.immutable.passport";

NSMutableDictionary* BaseQuery(const std::string& Key)
{
	return [NSMutableDictionary dictionaryWithDictionary:@{
		(__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
		(__bridge id)kSecAttrService : kService,
		(__bridge id)kSecAttrAccount : [NSString stringWithUTF8String:Key.c_str()],
	}];
}
} // namespace

bool AppleRandom(std::uint8_t* Out, std::size_t Len)
{
	return SecRandomCopyBytes(kSecRandomDefault, Len, Out) == errSecSuccess;
}

void AppleSha256(const std::uint8_t* Data, std::size_t Len, std::uint8_t Out[32])
{
	CC_SHA256(Data, static_cast<CC_LONG>(Len), Out);
}

bool AppleKeychainGet(const std::string& Key, std::string* Out)
{
	NSMutableDictionary* Query = BaseQuery(Key);
	Query[(__bridge id)kSecReturnData] = @YES;
	Query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
	CFTypeRef Result = nullptr;
	if (SecItemCopyMatching((__bridge CFDictionaryRef)Query, &Result) != errSecSuccess || !Result)
	{
		return false;
	}
	NSData* Data = (__bridge_transfer NSData*)Result;
	Out->assign(static_cast<const char*>(Data.bytes), Data.length);
	return true;
}

bool AppleKeychainSet(const std::string& Key, const std::string& Value)
{
	NSData* Data = [NSData dataWithBytes:Value.data() length:Value.size()];
	// Update in place first so a failure never destroys the existing token.
	NSDictionary* Update = @{(__bridge id)kSecValueData : Data};
	const OSStatus UpdateStatus = SecItemUpdate((__bridge CFDictionaryRef)BaseQuery(Key), (__bridge CFDictionaryRef)Update);
	if (UpdateStatus == errSecSuccess)
	{
		return true;
	}
	if (UpdateStatus != errSecItemNotFound)
	{
		return false;
	}
	NSMutableDictionary* Query = BaseQuery(Key);
	Query[(__bridge id)kSecValueData] = Data;
	// Readable after the first unlock, never migrated to another device or backup.
	Query[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
	return SecItemAdd((__bridge CFDictionaryRef)Query, nullptr) == errSecSuccess;
}

namespace
{
// The system holds the session only weakly while it is on screen; keep it until it finishes.
ASWebAuthenticationSession* GSession = nil;
ImmutablePassportAnchor* GAnchor = nil;
} // namespace

bool AppleStartLoginSession(const std::string& Url, const std::string& RedirectUri, std::function<void(std::string, bool)> Done)
{
	NSURL* Page = [NSURL URLWithString:[NSString stringWithUTF8String:Url.c_str()]];
	NSURL* Redirect = [NSURL URLWithString:[NSString stringWithUTF8String:RedirectUri.c_str()]];
	if (!Page || ![Page.scheme isEqualToString:@"https"] || !Redirect || Redirect.scheme.length == 0)
	{
		return false;
	}
	if (GSession)
	{
		[GSession cancel];
		GSession = nil;
	}
	ASWebAuthenticationSessionCompletionHandler Handler = ^(NSURL* Callback, NSError* Error) {
		GSession = nil;
		if (Callback)
		{
			Done(std::string(Callback.absoluteString.UTF8String), false);
		}
		else
		{
			// Cancelled by the player, or failed: either way the login did not finish.
			Done(std::string(), Error.code == ASWebAuthenticationSessionErrorCodeCanceledLogin);
		}
	};
	ASWebAuthenticationSession* Session = nil;
	if ([Redirect.scheme isEqualToString:@"https"])
	{
		// Universal Link callback. The OS only delivers it to an app whose Associated Domains entitlement lists the
		// host (webcredentials:<host>) and whose domain serves a matching apple-app-site-association file.
#if (defined(__IPHONE_17_4) && __IPHONE_OS_VERSION_MAX_ALLOWED >= 170400) || (defined(__MAC_14_4) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 140400)
		if (@available(iOS 17.4, macOS 14.4, *))
		{
			if (Redirect.host.length == 0)
			{
				return false;
			}
			ASWebAuthenticationSessionCallback* Callback =
				[ASWebAuthenticationSessionCallback callbackWithHTTPSHost:Redirect.host path:(Redirect.path.length ? Redirect.path : @"/")];
			Session = [[ASWebAuthenticationSession alloc] initWithURL:Page callback:Callback completionHandler:Handler];
		}
#endif
		if (!Session)
		{
			return false;  // OS or SDK too old for https callbacks
		}
	}
	else
	{
		Session = [[ASWebAuthenticationSession alloc] initWithURL:Page callbackURLScheme:Redirect.scheme completionHandler:Handler];
	}
	GAnchor = [ImmutablePassportAnchor new];
	Session.presentationContextProvider = GAnchor;
	// Shared cookies: the player's saved sessions and passkeys are the point of the system browser.
	Session.prefersEphemeralWebBrowserSession = NO;
	GSession = Session;
	if (![Session start])
	{
		GSession = nil;
		return false;
	}
	return true;
}

bool AppleKeychainErase(const std::string& Key)
{
	const OSStatus Status = SecItemDelete((__bridge CFDictionaryRef)BaseQuery(Key));
	return Status == errSecSuccess || Status == errSecItemNotFound;
}
} // namespace ImmutablePassportPlatform
#endif
