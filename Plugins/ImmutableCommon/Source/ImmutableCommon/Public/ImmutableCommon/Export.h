#pragma once

// Symbol export for the shared pieces. Unreal defines IMMUTABLECOMMON_API for the module (dllexport inside
// ImmutableCommon, dllimport in modules that depend on it); the CMake builds define nothing and get an empty macro.
#ifdef IMMUTABLECOMMON_API
#define IMTBL_COMMON_API IMMUTABLECOMMON_API
#else
#define IMTBL_COMMON_API
#endif
