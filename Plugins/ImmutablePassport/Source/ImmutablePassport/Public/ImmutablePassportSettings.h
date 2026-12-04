#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ImmutablePassportSettings.generated.h"

UENUM(BlueprintType)
enum class EImmutablePassportEnvironment : uint8
{
	/** Immutable zkEVM Testnet (chain 13473). */
	Sandbox,
	/** Immutable zkEVM Mainnet (chain 13371). */
	Production
};

/** Project Settings > Plugins > Immutable Passport. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Immutable Passport"))
class IMMUTABLEPASSPORT_API UImmutablePassportSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UImmutablePassportSettings() { CategoryName = TEXT("Plugins"); }

	/** Client ID from Immutable Hub. */
	UPROPERTY(Config, EditAnywhere, Category = "Passport")
	FString ClientId;

	/**
	 * Must match a redirect URI registered for the client. mygame://callback; an https link (iOS 17.4+, Mac 14.4+, Android
	 * App Link); or on Windows and Linux http://127.0.0.1:8080/callback, which the plugin listens on itself.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Passport")
	FString RedirectUri;

	/** Optional. Where the browser returns after logout. */
	UPROPERTY(Config, EditAnywhere, Category = "Passport")
	FString LogoutRedirectUri;

	/**
	 * Android only: the scheme of RedirectUri, e.g. "mygame". Registers the app to receive the login redirect.
	 * Set AndroidRedirectHost too to use a verified https App Link instead of a custom scheme (recommended: another
	 * app can claim a custom scheme).
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Passport|Android")
	FString AndroidRedirectScheme;

	/** Android only: host of an https App Link redirect, e.g. "mygame.example.com". Leave empty for a custom scheme. */
	UPROPERTY(Config, EditAnywhere, Category = "Passport|Android")
	FString AndroidRedirectHost;

	/** Leave empty for production (https://auth.immutable.com). Must be https. */
	UPROPERTY(Config, EditAnywhere, Category = "Passport|Advanced")
	FString AuthenticationDomain;

	/** Which zkEVM network the wallet talks to. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	EImmutablePassportEnvironment Environment = EImmutablePassportEnvironment::Sandbox;

	/** Token used to pay relayer fees. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	FString FeeTokenSymbol = TEXT("IMX");

	/** Submit a wallet-deploying transaction before the first message signature. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	bool bForceDeployBeforeMessageSignature = false;

	/** Optional overrides for the Environment's endpoints (https, no trailing slash). Empty = use the preset. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Advanced")
	FString RpcUrlOverride;
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Advanced")
	FString RelayerUrlOverride;
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Advanced")
	FString ApiUrlOverride;
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Advanced")
	FString MagicTeeUrlOverride;
};
