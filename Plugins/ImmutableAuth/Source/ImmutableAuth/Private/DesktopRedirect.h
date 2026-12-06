#pragma once

#include "CoreMinimal.h"

#if !PLATFORM_ANDROID && !PLATFORM_APPLE
namespace ImmutableAuthPlatform
{
/**
 * Custom-scheme sign-in on Windows and Linux (mygame://callback). The OS starts the game with the redirect URL as an
 * argument. When the game is already running, that second process drops the URL into a spool directory under the
 * project's Saved folder and exits; the running game polls the directory and completes the login. The core still
 * checks `state`, so a local process writing to the spool cannot complete or cancel a login (same model as the
 * loopback listener).
 */

/** Registers this executable as the current user's handler for Scheme (HKCU on Windows, a .desktop file on Linux). Returns "" or why not. */
FString RegisterProtocolHandler(const FString& Scheme);

/**
 * If the command line carries the redirect for RedirectUri, writes it to the spool (once per process). Returns true
 * when another game instance is alive to receive it: the caller should then exit this process.
 */
bool SpoolLaunchRedirect(const FString& RedirectUri);

/** Polls the spool on the game thread and passes each fresh redirect on. Replaces any earlier callback. */
void StartRedirectSpool(TFunction<void(const FString&)> OnRedirect);
void StopRedirectSpool();
} // namespace ImmutableAuthPlatform
#endif
