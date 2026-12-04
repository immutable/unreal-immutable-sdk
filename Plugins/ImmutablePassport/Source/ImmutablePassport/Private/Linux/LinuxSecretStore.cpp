#include "UnrealPorts.h"

#if PLATFORM_LINUX
#include <dlfcn.h>

// The Secret Service (GNOME Keyring, KWallet's Secret Service bridge) through libsecret, loaded at run time with
// dlopen so the plugin has no link-time dependency and a machine without it simply gets no store (login fails
// closed). No crypto here: the service encrypts the item. Calls are synchronous D-Bus round trips and may block
// while the keyring is locked and the user is asked to unlock it.
namespace ImmutablePassportPlatform
{
namespace
{
// Mirrors struct _SecretSchema from libsecret's secret-schema.h (stable ABI, version 0.x).
struct FSecretSchema
{
	const char* Name;
	int Flags;  // SECRET_SCHEMA_NONE
	struct { const char* Name; int Type; } Attributes[32];  // SECRET_SCHEMA_ATTRIBUTE_STRING = 0
	int Reserved;
	void* Reserved1; void* Reserved2; void* Reserved3; void* Reserved4; void* Reserved5; void* Reserved6; void* Reserved7;
};

const FSecretSchema GSchema = {"com.immutable.passport", 0, {{"key", 0}, {nullptr, 0}}, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

using FStoreFn = int (*)(const void*, const char*, const char*, const char*, void*, void**, ...);
using FLookupFn = char* (*)(const void*, void*, void**, ...);
using FClearFn = int (*)(const void*, void*, void**, ...);
using FFreeFn = void (*)(char*);
using FErrorFreeFn = void (*)(void*);

struct FSecretApi
{
	FStoreFn Store = nullptr;
	FLookupFn Lookup = nullptr;
	FClearFn Clear = nullptr;
	FFreeFn Free = nullptr;
	FErrorFreeFn ErrorFree = nullptr;
	bool Ok() const { return Store && Lookup && Clear && Free && ErrorFree; }
};

const FSecretApi& Api()
{
	static const FSecretApi Loaded = []
	{
		FSecretApi A;
		void* Secret = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
		void* Glib = dlopen("libglib-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
		if (Secret && Glib)
		{
			A.Store = reinterpret_cast<FStoreFn>(dlsym(Secret, "secret_password_store_sync"));
			A.Lookup = reinterpret_cast<FLookupFn>(dlsym(Secret, "secret_password_lookup_sync"));
			A.Clear = reinterpret_cast<FClearFn>(dlsym(Secret, "secret_password_clear_sync"));
			A.Free = reinterpret_cast<FFreeFn>(dlsym(Secret, "secret_password_free"));
			A.ErrorFree = reinterpret_cast<FErrorFreeFn>(dlsym(Glib, "g_error_free"));
		}
		return A;
	}();
	return Loaded;
}
} // namespace

bool LinuxSecretGet(const std::string& Key, std::string* Out)
{
	const FSecretApi& A = Api();
	if (!A.Ok())
	{
		return false;
	}
	void* Error = nullptr;
	char* Value = A.Lookup(&GSchema, nullptr, &Error, "key", Key.c_str(), nullptr);
	if (Error)
	{
		A.ErrorFree(Error);
	}
	if (!Value)
	{
		return false;
	}
	Out->assign(Value);
	A.Free(Value);  // wipes the buffer before freeing it
	return true;
}

bool LinuxSecretSet(const std::string& Key, const std::string& Value)
{
	const FSecretApi& A = Api();
	if (!A.Ok() || Value.find('\0') != std::string::npos)
	{
		return false;
	}
	void* Error = nullptr;
	// "default" is SECRET_COLLECTION_DEFAULT. Storing over an existing item with the same attributes replaces it.
	const int Ok = A.Store(&GSchema, "default", "Immutable Passport", Value.c_str(), nullptr, &Error, "key", Key.c_str(), nullptr);
	if (Error)
	{
		A.ErrorFree(Error);
		return false;
	}
	return Ok != 0;
}

bool LinuxSecretErase(const std::string& Key)
{
	const FSecretApi& A = Api();
	if (!A.Ok())
	{
		return false;
	}
	void* Error = nullptr;
	A.Clear(&GSchema, nullptr, &Error, "key", Key.c_str(), nullptr);
	if (Error)
	{
		A.ErrorFree(Error);
		return false;  // service unreachable or locked: we cannot say the token is gone
	}
	return true;  // removed, or there was nothing to remove
}
} // namespace ImmutablePassportPlatform
#endif
