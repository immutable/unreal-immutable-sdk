#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ImmutablePassportSubsystem.generated.h"

UENUM(BlueprintType)
enum class EImmutablePassportLoginMethod : uint8
{
	/** Show Passport's own sign-in page. */
	Default,
	Email,
	Google,
	Apple,
	Facebook
};

UENUM(BlueprintType)
enum class EImmutablePassportMarketingConsent : uint8
{
	NotSet,
	OptedIn,
	Unsubscribed,
	Subscribed
};

USTRUCT(BlueprintType)
struct IMMUTABLEPASSPORT_API FImmutablePassportUser
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString Sub;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString Email;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString Nickname;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString Username;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString IdToken;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString AccessToken;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") bool bHasZkEvm = false;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString ZkEvmAddress;
};

/** The answer to one wallet request. On failure ErrorCode is an EIP-1193 / JSON-RPC code. */
USTRUCT(BlueprintType)
struct FImmutablePassportWalletResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Passport") bool bSuccess = false;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString ResultJson;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") int32 ErrorCode = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Passport") FString ErrorMessage;
};

/** Per-call completion for C++ callers. Runs once, on the game thread, on a later frame than the call. */
DECLARE_DELEGATE_OneParam(FImmutablePassportWalletCallback, const FImmutablePassportWalletResult&);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FImmutablePassportUserDelegate, bool, bSuccess, const FString&, Error, const FImmutablePassportUser&, User);
/** RequestId is the id returned by the call this answers. On failure ErrorCode is an EIP-1193 / JSON-RPC code (e.g. -32003 = rejected by the guardian, 4100 = not signed in or no wallet). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FImmutablePassportWalletDelegate, int32, RequestId, bool, bSuccess, const FString&, ResultJson, int32, ErrorCode, const FString&, ErrorMessage);
/** The guardian wants the player to confirm a request. Show your own UI, then call RespondToConfirmation. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutablePassportConfirmationDelegate, bool, bIsTransaction);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutablePassportStatusDelegate, bool, bSuccess, const FString&, Error);

/** A device login is waiting for the player: show UserCode and VerificationUri (or a QR of VerificationUriComplete). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FImmutablePassportDeviceCodeDelegate, const FString&, UserCode, const FString&, VerificationUri, const FString&, VerificationUriComplete, int32, ExpiresInSeconds);

namespace imtbl::passport { class AuthClient; class WalletClient; }

/**
 * Passport: sign-in (M1) and the zkEVM wallet (M2), native, no webview.
 *
 * Sign-in: call Login, which opens the system browser. The app must forward the redirect
 * (deep link) it receives to HandleRedirect. Results arrive on OnLoginComplete.
 */
UCLASS()
class IMMUTABLEPASSPORT_API UImmutablePassportSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UImmutablePassportSubsystem();
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual ~UImmutablePassportSubsystem() override;

	/** False when the settings are missing or invalid; the reason is in the log. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Passport")
	bool IsConfigured() const { return Client.IsValid(); }

	/** True when a refresh token is stored, so RequestUser can restore the session. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Passport")
	bool HasStoredSession() const;

	/** Opens the system browser to sign in. Returns false (with Error) if it could not start. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	bool Login(EImmutablePassportLoginMethod Method, const FString& Email, EImmutablePassportMarketingConsent Consent, FString& Error);

	/**
	 * Sign-in for platforms with no usable browser redirect (consoles): the player approves on a phone or PC. Fires
	 * OnDeviceCodeReady with the code to show, then OnLoginComplete when they approve, decline or it expires.
	 * Failures, including a backend that does not support the device flow, also arrive on OnLoginComplete.
	 * Returns false (with Error) only if Passport is not configured. CancelLogin stops it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	bool LoginWithDeviceCode(FString& Error);

	/** Like Login but returns the URL instead of opening it, for apps that open it themselves. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	bool BeginLogin(EImmutablePassportLoginMethod Method, const FString& Email, EImmutablePassportMarketingConsent Consent, FString& OutUrl, FString& Error);

	/** Forward every deep link the app receives. Links that are not the Passport redirect are ignored. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	void HandleRedirect(const FString& Url);

	/** Drops the pending login without telling anyone. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	void CancelLogin();

	/** The player left the browser without finishing: cancels the pending login and fires OnLoginComplete(false). Android calls this itself; elsewhere call it if you can tell. Does nothing if no login is pending. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	void HandleLoginAbandoned();

	/** Returns the current user with fresh tokens, refreshing if needed. Result on OnUserReady. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	void RequestUser();

	/**
	 * Clears the local session (and revokes the refresh token). Result on OnLogoutComplete, which reports the local
	 * logout only. With bEndBrowserSession the system browser is also sent to Immutable's logout page, so the next
	 * Login asks for credentials again (shared devices); it returns to LogoutRedirectUri if set. Whether that
	 * ends the single sign-on session server-side is unconfirmed.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport")
	void Logout(bool bEndBrowserSession = false);

	// ---- Wallet (zkEVM). Every call returns a RequestId; the answer arrives on OnWalletResponse. ----

	/** Raw EIP-1193 request. ParamsJson is a JSON array (or empty). See WalletClient for the supported methods. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 WalletRequest(const FString& Method, const FString& ParamsJson);

	/** Same as WalletRequest, but answers this call through Callback instead of the shared OnWalletResponse. (OnWalletResponse also fires.) Blueprint users: use the async nodes in ImmutablePassportAsyncActions.h. */
	int32 WalletRequestWithCallback(const FString& Method, const FString& ParamsJson, FImmutablePassportWalletCallback Callback);

	/** eth_requestAccounts: returns the wallet address, creating the wallet on first use. Needs a signed-in user. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 ConnectWallet();

	/** eth_sendTransaction. ValueWei is a decimal or 0x string. Result: the transaction hash. Rejected (-32003) if the guardian requires confirmation. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 SendTransaction(const FString& To, const FString& DataHex, const FString& ValueWei);

	/** personal_sign. Result: the signature as a JSON string. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 SignMessage(const FString& Message);

	/** eth_signTypedData_v4. TypedDataJson is the full EIP-712 payload. Result: the signature as a JSON string. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 SignTypedData(const FString& TypedDataJson);

	/** eth_getBalance of Address (default: the connected wallet). Result: hex wei as a JSON string. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 GetBalance(const FString& Address);

	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	int32 GetTransactionReceipt(const FString& TransactionHash);

	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport|Wallet") FImmutablePassportWalletDelegate OnWalletResponse;

	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport") FImmutablePassportDeviceCodeDelegate OnDeviceCodeReady;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport") FImmutablePassportUserDelegate OnLoginComplete;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport") FImmutablePassportUserDelegate OnUserReady;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport") FImmutablePassportStatusDelegate OnLogoutComplete;

	/** Fires when the guardian asks for confirmation. If nothing is bound, such requests are rejected (-32003). Answer once with RespondToConfirmation. */
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Passport|Wallet") FImmutablePassportConfirmationDelegate OnConfirmationRequested;

	/** Answer to OnConfirmationRequested: true continues the request, false rejects it. Ignored if nothing is waiting. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet")
	void RespondToConfirmation(bool bApproved);

private:
	bool bLoginPending = false;
	int32 LoginSerial = 0;  // identifies the current login so a stale browser callback cannot cancel a newer one
	TFunction<void(bool)> PendingConfirmation;
	struct FPorts;
	// TSharedPtr, not TUniquePtr: UHT's .gen.cpp instantiates this class's special members where these are
	// still incomplete types, and a shared pointer captures its deleter at MakeShared time.
	TSharedPtr<FPorts> Ports;
	TSharedPtr<imtbl::passport::AuthClient> Client;
	TSharedPtr<imtbl::passport::WalletClient> Wallet;  // after Client: destroyed first
	int32 NextRequestId = 1;
	FString ConnectedAddress;
	int32 Submit(const FString& Method, const FString& ParamsJson, FImmutablePassportWalletCallback Callback = FImmutablePassportWalletCallback());
};
