#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ImmutableAuthSettings.generated.h"

/** Project Settings > Plugins > Immutable Auth. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Immutable Auth"))
class IMMUTABLEAUTH_API UImmutableAuthSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UImmutableAuthSettings() { CategoryName = TEXT("Plugins"); }

	/**
	 * Configure from these settings when the game starts. Turn off to call UImmutableAuthSubsystem::Configure yourself
	 * with values from your own config; the subsystem then stays unconfigured until you do.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Auth")
	bool bAutoInitialize = true;

	/** Client ID from Immutable Hub. */
	UPROPERTY(Config, EditAnywhere, Category = "Auth")
	FString ClientId;

	/**
	 * Must match a redirect URI registered for the client. mygame://callback; an https link (iOS 17.4+, Mac 14.4+, Android
	 * App Link); or on Windows and Linux http://127.0.0.1:8080/callback, which the plugin listens on itself.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Auth")
	FString RedirectUri;

	/** Optional. Where the browser returns after logout. */
	UPROPERTY(Config, EditAnywhere, Category = "Auth")
	FString LogoutRedirectUri;

	/**
	 * Android only: the scheme of RedirectUri, e.g. "mygame". Registers the app to receive the login redirect.
	 * Set AndroidRedirectHost too to use a verified https App Link instead of a custom scheme (recommended: another
	 * app can claim a custom scheme).
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Auth|Android")
	FString AndroidRedirectScheme;

	/** Android only: host of an https App Link redirect, e.g. "mygame.example.com". Leave empty for a custom scheme. */
	UPROPERTY(Config, EditAnywhere, Category = "Auth|Android")
	FString AndroidRedirectHost;

	/**
	 * Windows and Linux with a custom-scheme RedirectUri: register this game as the current user's handler for the scheme
	 * at startup (HKCU, or a .desktop file plus xdg-mime). Off by default: a shipped game's installer should own the
	 * registration. Never registers in the editor.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Auth|Desktop")
	bool bRegisterProtocolHandler = false;

	/** Leave empty for production (https://auth.immutable.com). Must be https. */
	UPROPERTY(Config, EditAnywhere, Category = "Auth|Advanced")
	FString AuthenticationDomain;
};
