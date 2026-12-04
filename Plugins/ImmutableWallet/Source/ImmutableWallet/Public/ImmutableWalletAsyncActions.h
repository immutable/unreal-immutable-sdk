#pragma once

#include "CoreMinimal.h"
#include "ImmutableWalletSubsystem.h"
#include "Kismet/BlueprintAsyncActionBase.h"

#include "ImmutableWalletAsyncActions.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutableWalletActionSucceeded, const FString&, ResultJson);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FImmutableWalletActionFailed, EImmutableWalletError, Error, int32, ErrorCode, const FString&, ErrorMessage);

/**
 * Blueprint nodes for the wallet, each with Success / Failed exec pins. Success carries the raw result as JSON:
 * the address list for Connect, the transaction hash for Send Transaction, the receipt for Send Transaction And Wait
 * and Wait For Receipt, the signature (a JSON string) for the signing nodes.
 */
UCLASS()
class IMMUTABLEWALLET_API UImmutableWalletAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Connect Wallet"))
	static UImmutableWalletAction* ConnectWallet(UObject* WorldContextObject);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Send Transaction"))
	static UImmutableWalletAction* SendTransaction(UObject* WorldContextObject, const FString& To, const FString& DataHex, const FString& ValueWei);

	/** Sends, then waits until the transaction is mined. A reverted transaction fails with Reverted. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Send Transaction And Wait"))
	static UImmutableWalletAction* SendTransactionAndWait(UObject* WorldContextObject, const FString& To, const FString& DataHex, const FString& ValueWei, float TimeoutSeconds = 120.f);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Wait For Receipt"))
	static UImmutableWalletAction* WaitForReceipt(UObject* WorldContextObject, const FString& TransactionHash, float TimeoutSeconds = 120.f);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Sign Message"))
	static UImmutableWalletAction* SignMessage(UObject* WorldContextObject, const FString& Message);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Wallet Request"))
	static UImmutableWalletAction* WalletRequest(UObject* WorldContextObject, const FString& Method, const FString& ParamsJson);

	UPROPERTY(BlueprintAssignable) FImmutableWalletActionSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutableWalletActionFailed Failed;

	virtual void Activate() override;

private:
	enum class EKind : uint8 { Connect, Send, SendAndWait, WaitForReceipt, Sign, Raw };
	static UImmutableWalletAction* Make(UObject* WorldContextObject, EKind Kind);
	void Complete(const FImmutableWalletResult& Result);

	TWeakObjectPtr<UObject> WorldContext;
	EKind Kind = EKind::Raw;
	FString A, B, C;  // To/Hash/Message/Method, Data/Params, Value
	float TimeoutSeconds = 120.f;
};
