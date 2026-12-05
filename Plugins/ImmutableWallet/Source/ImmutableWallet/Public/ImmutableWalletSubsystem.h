#pragma once

#include "CoreMinimal.h"
#include "ImmutableWalletSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ImmutableWalletSubsystem.generated.h"

class UImmutableAuthSubsystem;

/** Why a wallet request failed. The numeric EIP-1193 / JSON-RPC code is in the result too. */
UENUM(BlueprintType)
enum class EImmutableWalletError : uint8
{
	None,
	/** The wallet settings are missing or invalid, or ImmutableAuth is not configured. */
	NotConfigured,
	/** 4100: no signed-in user, or ConnectWallet has not succeeded. */
	NotConnected,
	/** 4001: the player refused. */
	UserRejected,
	/** -32003: the guardian rejected it (or confirmation was required and nobody answered yes). */
	GuardianRejected,
	/** -32602: bad arguments. */
	InvalidParams,
	/** 4200: method not supported. */
	Unsupported,
	/** -32015: the transaction was mined but reverted. */
	Reverted,
	/** Timed out waiting for a receipt. The transaction may still be mined. */
	Timeout,
	/** -32000 and -32603 and anything else. */
	Failed
};

/** The answer to one wallet request. On failure ErrorCode is an EIP-1193 / JSON-RPC code. */
USTRUCT(BlueprintType)
struct IMMUTABLEWALLET_API FImmutableWalletResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Wallet") bool bSuccess = false;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Wallet") FString ResultJson;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Wallet") EImmutableWalletError Error = EImmutableWalletError::None;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Wallet") int32 ErrorCode = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Wallet") FString ErrorMessage;
};

/** Per-call completion for C++ callers. Runs once, on the game thread, on a later frame than the call. */
DECLARE_DELEGATE_OneParam(FImmutableWalletCallback, const FImmutableWalletResult&);

/** RequestId is the id returned by the call this answers. On failure ErrorCode is an EIP-1193 / JSON-RPC code (e.g. -32003 = rejected by the guardian, 4100 = not signed in or no wallet). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FImmutableWalletResponseDelegate, int32, RequestId, bool, bSuccess, const FString&, ResultJson, int32, ErrorCode, const FString&, ErrorMessage);
/** The guardian wants the player to confirm a request. Show your own UI, including Summary (what would be signed: targets, values, data, or the message), then call RespondToConfirmation. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutableWalletConfirmationDelegate, bool, bIsTransaction, const FString&, Summary);
/** The connected wallet changed: ConnectWallet succeeded (bConnected, Address) or the user signed out (false, empty). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutableWalletStateDelegate, bool, bConnected, const FString&, Address);

namespace imtbl::passport { class WalletClient; }

/**
 * Immutable zkEVM wallet: connect, send transactions, sign messages. Needs the ImmutableAuth plugin, configured and with
 * a signed-in user. Every call returns a RequestId; the answer arrives on OnWalletResponse (or a per-call callback).
 * Not created on dedicated servers or in commandlets.
 */
UCLASS()
class IMMUTABLEWALLET_API UImmutableWalletSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UImmutableWalletSubsystem();
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual ~UImmutableWalletSubsystem() override;

	/** False when ImmutableAuth is not configured or the wallet settings are invalid; the reason is in the log. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Wallet")
	bool IsConfigured() const { return Wallet.IsValid(); }

	/** Configures at runtime. Only needed when Project Settings > Immutable Wallet > Auto Initialize is off. Replaces any earlier configuration. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	bool Configure(const FImmutableWalletConfig& Config, FString& Error);

	/** True after ConnectWallet succeeded for the current user. Reset on sign-out and on a new login. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Wallet")
	bool IsWalletConnected() const { return !ConnectedAddress.IsEmpty(); }

	/** The connected wallet address, or empty. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Wallet")
	FString GetWalletAddress() const { return ConnectedAddress; }

	/** Raw EIP-1193 request. ParamsJson is a JSON array (or empty). See WalletClient for the supported methods. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 WalletRequest(const FString& Method, const FString& ParamsJson);

	/** Same as WalletRequest, but answers this call through Callback instead of OnWalletResponse. (OnWalletResponse also fires.) Blueprint users: use the async nodes in ImmutableWalletAsyncActions.h. */
	int32 WalletRequestWithCallback(const FString& Method, const FString& ParamsJson, FImmutableWalletCallback Callback);

	/** eth_requestAccounts: returns the wallet address, creating the wallet on first use. Needs a signed-in user. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 ConnectWallet();

	/** eth_sendTransaction. ValueWei is a decimal or 0x string. Result: the transaction hash. Rejected (-32003) if the guardian requires confirmation. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 SendTransaction(const FString& To, const FString& DataHex, const FString& ValueWei);

	int32 SendTransactionWithCallback(const FString& To, const FString& DataHex, const FString& ValueWei, FImmutableWalletCallback Callback);

	/** personal_sign. Result: the signature as a JSON string. Fails with 4100 until ConnectWallet succeeded. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 SignMessage(const FString& Message);

	int32 SignMessageWithCallback(const FString& Message, FImmutableWalletCallback Callback);

	/** eth_signTypedData_v4. TypedDataJson is the full EIP-712 payload. Result: the signature as a JSON string. Fails with 4100 until ConnectWallet succeeded. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 SignTypedData(const FString& TypedDataJson);

	/** eth_getBalance of Address (default: the connected wallet). Result: hex wei as a JSON string. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 GetBalance(const FString& Address);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	int32 GetTransactionReceipt(const FString& TransactionHash);

	/**
	 * Polls for the receipt of TransactionHash every two seconds until it is mined. Callback gets the receipt as
	 * ResultJson; a receipt with status 0 fails with Reverted (-32015, receipt in ResultJson), and running past
	 * TimeoutSeconds fails with Timeout. A timeout does not mean the transaction failed.
	 */
	void WaitForTransactionReceipt(const FString& TransactionHash, float TimeoutSeconds, FImmutableWalletCallback Callback);

	/** SendTransaction, then WaitForTransactionReceipt. Callback runs once, when mined, reverted, failed or timed out. */
	void SendTransactionAndWait(const FString& To, const FString& DataHex, const FString& ValueWei, float TimeoutSeconds, FImmutableWalletCallback Callback);

	UPROPERTY(BlueprintAssignable, Category = "Immutable|Wallet") FImmutableWalletResponseDelegate OnWalletResponse;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Wallet") FImmutableWalletStateDelegate OnWalletStateChanged;

	/** Fires when the guardian asks for confirmation. If nothing is bound, such requests are rejected (-32003). Answer once with RespondToConfirmation. */
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Wallet") FImmutableWalletConfirmationDelegate OnConfirmationRequested;

	/** Answer to OnConfirmationRequested: true continues the request, false rejects it. Ignored if nothing is waiting. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	void RespondToConfirmation(bool bApproved);

	/**
	 * With hosted confirmation: stops waiting for the browser and rejects the request (-32003). Call it if the player
	 * says they closed the page. The wallet cannot see the browser close; without this it waits up to five minutes.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Wallet")
	void CancelPendingConfirmation();

private:
	using FRawCallback = TFunction<void(const FImmutableWalletResult&)>;
	// Runs the request and answers Done on a later frame. No OnWalletResponse event.
	void SubmitRaw(const FString& Method, const FString& ParamsJson, FRawCallback Done);
	int32 Submit(const FString& Method, const FString& ParamsJson, FImmutableWalletCallback Callback = FImmutableWalletCallback());
	// A request that fails before reaching the core (for example a signature with no connected wallet).
	int32 SubmitFailure(int32 Code, const FString& Message, FImmutableWalletCallback Callback);
	void PollReceipt(const FString& TransactionHash, double Deadline, TSharedRef<FRawCallback> Done);
	void HandleSessionChanged();
	void SetConnectedAddress(const FString& Address);

	TWeakObjectPtr<UImmutableAuthSubsystem> Auth;
	FDelegateHandle SessionHandle;
	TFunction<void(bool)> PendingConfirmation;
	// TSharedPtr: see UImmutableAuthSubsystem for why not TUniquePtr.
	TSharedPtr<imtbl::passport::WalletClient> Wallet;
	int32 NextRequestId = 1;
	FString ConnectedAddress;
};
