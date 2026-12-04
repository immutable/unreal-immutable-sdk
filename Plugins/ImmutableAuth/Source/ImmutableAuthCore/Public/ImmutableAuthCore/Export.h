#pragma once

// Symbol export for the pieces of the Auth core that the Wallet plugin links against (Value, Url, Crypto). Unreal
// defines IMMUTABLEAUTH_API for the module (dllexport inside ImmutableAuth, dllimport in modules that depend on it);
// the CMake builds define nothing and get an empty macro.
#ifdef IMMUTABLEAUTH_API
#define IMTBL_API IMMUTABLEAUTH_API
#else
#define IMTBL_API
#endif
