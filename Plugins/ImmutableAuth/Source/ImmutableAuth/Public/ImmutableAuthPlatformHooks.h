#pragma once

#include "CoreMinimal.h"
#include "ImmutableAuthCore/Ports.h"

namespace ImmutableAuthPlatform
{
/**
 * Supplies the secure store for the refresh token, in place of the built-in one. For platforms the plugin cannot
 * reach: consoles, whose save-data and encryption APIs are under NDA. Call it before the first game instance starts
 * (your module's StartupModule). The store must keep the value encrypted and private to the app; if it cannot,
 * return false from Set so login fails instead of leaving a token unprotected. Pass null to go back to the built-in
 * store. Game thread only.
 */
IMMUTABLEAUTH_API void RegisterSecureStore(TSharedPtr<imtbl::passport::ISecureStore> Store);
} // namespace ImmutableAuthPlatform
