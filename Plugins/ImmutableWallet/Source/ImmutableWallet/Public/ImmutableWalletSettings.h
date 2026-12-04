#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ImmutableWalletSettings.generated.h"

UENUM(BlueprintType)
enum class EImmutableWalletEnvironment : uint8
{
	/** Immutable zkEVM Testnet (chain 13473). */
	Sandbox,
	/** Immutable zkEVM Mainnet (chain 13371). */
	Production
};

/** Which network the wallet talks to. Settings, or runtime values handed to Configure when bAutoInitialize is off. */
USTRUCT(BlueprintType)
struct IMMUTABLEWALLET_API FImmutableWalletConfig
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") EImmutableWalletEnvironment Environment = EImmutableWalletEnvironment::Sandbox;
	/** Token used to pay relayer fees. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString FeeTokenSymbol = TEXT("IMX");
	/** Submit a wallet-deploying transaction before the first message signature. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") bool bForceDeployBeforeMessageSignature = false;
	/** Optional overrides for the Environment's endpoints (https, no trailing slash). Empty = use the preset. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString RpcUrlOverride;
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString RelayerUrlOverride;
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString ApiUrlOverride;
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString MagicTeeUrlOverride;
	/** Refuse a relayer fee above this many wei of the fee token (decimal). Empty = no cap. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString MaxFeeWei;
	/**
	 * Confirm on Passport's hosted page in the system browser instead of in the game. When the guardian asks for
	 * confirmation the browser opens, the player approves there, and the wallet waits until the server says so. A game
	 * cannot answer for the player. Off by default: it depends on the page working outside a popup, which is
	 * unconfirmed with Immutable. Takes precedence over OnConfirmationRequested.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") bool bUseHostedConfirmation = false;
	/** Optional override for the hosted pages' domain (https, no trailing slash). Empty = the Environment's Passport domain. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Wallet") FString PassportDomainOverride;
};

/** Project Settings > Plugins > Immutable Wallet. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Immutable Wallet"))
class IMMUTABLEWALLET_API UImmutableWalletSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UImmutableWalletSettings() { CategoryName = TEXT("Plugins"); }

	/**
	 * Configure from these settings when the game starts. Turn off to call UImmutableWalletSubsystem::Configure
	 * yourself; the wallet then stays unconfigured until you do.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	bool bAutoInitialize = true;

	/** Which zkEVM network the wallet talks to. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	EImmutableWalletEnvironment Environment = EImmutableWalletEnvironment::Sandbox;

	/** Token used to pay relayer fees. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	FString FeeTokenSymbol = TEXT("IMX");

	/** Submit a wallet-deploying transaction before the first message signature. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	bool bForceDeployBeforeMessageSignature = false;

	/** See FImmutableWalletConfig::MaxFeeWei. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet")
	FString MaxFeeWei;

	/** See FImmutableWalletConfig::bUseHostedConfirmation. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Confirmation")
	bool bUseHostedConfirmation = false;

	/** See FImmutableWalletConfig::PassportDomainOverride. */
	UPROPERTY(Config, EditAnywhere, Category = "Wallet|Confirmation|Advanced")
	FString PassportDomainOverride;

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
