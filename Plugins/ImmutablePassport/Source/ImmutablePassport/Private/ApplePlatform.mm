#include "UnrealPorts.h"

#if PLATFORM_APPLE
#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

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

bool AppleKeychainErase(const std::string& Key)
{
	const OSStatus Status = SecItemDelete((__bridge CFDictionaryRef)BaseQuery(Key));
	return Status == errSecSuccess || Status == errSecItemNotFound;
}
} // namespace ImmutablePassportPlatform
#endif
