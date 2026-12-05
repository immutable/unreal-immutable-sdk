#pragma once

#include "CoreMinimal.h"
#include <string>

namespace ImmutableWalletPlatform
{
inline FString FromStd(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
inline std::string ToStd(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }
} // namespace ImmutableWalletPlatform
