#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ImmutableAuthSubsystem.generated.h"

UENUM(BlueprintType)
enum class EImmutableAuthLoginMethod : uint8
{
	/** Show Passport's own sign-in page. */
	Default,
	Email,
	Google,
	Apple,
	Facebook
};

UENUM(BlueprintType)
enum class EImmutableAuthMarketingConsent : uint8
{
	NotSet,
	OptedIn,
	Unsubscribed,
	Subscribed
};

/** Why an Auth call failed. Branch on this, not on the message text. */
UENUM(BlueprintType)
enum class EImmutableAuthError : uint8
{
	None,
	/** Missing or invalid settings, or Configure was not called. */
	NotConfigured,
	InvalidArgument,
	/** The player closed the browser, or the app cancelled. */
	Cancelled,
	/** The player declined, or the server refused the login. */
	AccessDenied,
	/** No response from the server. A stored session is kept: try again. */
	Network,
	/** Unexpected server response. A stored session is kept. */
	Server,
	InvalidResponse,
	/** No session. Call Login. */
	NotLoggedIn,
	/** The refresh token was rejected and the session cleared. Call Login. */
	SessionExpired,
	/** The refresh token could not be stored securely; the login was discarded. */
	SecureStore,
	/** Anything else, including a login that expired. */
	Unknown
};

/** Who is signed in. Tokens are not here: they stay out of Blueprint and delegates (see GetTokens). */
USTRUCT(BlueprintType)
struct IMMUTABLEAUTH_API FImmutableAuthUser
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") FString Sub;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") FString Email;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") FString Nickname;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") FString Username;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") bool bHasZkEvm = false;
	UPROPERTY(BlueprintReadOnly, Category = "Immutable|Auth") FString ZkEvmAddress;
};

/** The player's tokens, for a game server that verifies the player. C++ only: never put these in Blueprint or logs. */
struct IMMUTABLEAUTH_API FImmutableAuthTokens
{
	FString IdToken;
	FString AccessToken;
};

/** Settings, or runtime values handed to Configure when bAutoInitialize is off. */
USTRUCT(BlueprintType)
struct IMMUTABLEAUTH_API FImmutableAuthConfig
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Auth") FString ClientId;
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Auth") FString RedirectUri;
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Auth") FString LogoutRedirectUri;
	/** Empty for production (https://auth.immutable.com). Must be https. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Auth") FString AuthenticationDomain;
	/** Windows and Linux with a custom-scheme RedirectUri: register this game as the current user's handler for the scheme. */
	UPROPERTY(BlueprintReadWrite, Category = "Immutable|Auth") bool bRegisterProtocolHandler = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FImmutableAuthUserDelegate, bool, bSuccess, EImmutableAuthError, ErrorCode, const FString&, Error, const FImmutableAuthUser&, User);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FImmutableAuthStatusDelegate, bool, bSuccess, EImmutableAuthError, ErrorCode, const FString&, Error);
/** A device login is waiting for the player: show UserCode and VerificationUri (or a QR of VerificationUriComplete). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FImmutableAuthDeviceCodeDelegate, const FString&, UserCode, const FString&, VerificationUri, const FString&, VerificationUriComplete, int32, ExpiresInSeconds);
/** The signed-in user changed: a login finished or Logout ran. C++ only; the wallet uses it to forget its address. */
DECLARE_MULTICAST_DELEGATE(FImmutableAuthSessionChanged);

namespace imtbl::passport { class AuthClient; class ITokenSource; class IHttpClient; class IScheduler; }

/**
 * Immutable sign-in: OAuth authorization code + PKCE in the system browser, no webview.
 *
 * Call Login, which opens the browser; on Windows and Linux with a loopback redirect URI and on Apple and Android the
 * plugin receives the redirect itself, otherwise forward the deep link to HandleRedirect. Results arrive on
 * OnLoginComplete. Not created on dedicated servers or in commandlets.
 */
UCLASS()
class IMMUTABLEAUTH_API UImmutableAuthSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UImmutableAuthSubsystem();
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual ~UImmutableAuthSubsystem() override;

	/** False when the settings are missing or invalid; the reason is in the log. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Auth")
	bool IsConfigured() const { return Client.IsValid(); }

	/**
	 * Configures from values at runtime (for games that read their client id from their own config). Only needed when
	 * Project Settings > Immutable Auth > Auto Initialize is off; calling it again replaces the configuration and drops
	 * any login in progress. The Android redirect scheme and host are build-time settings and cannot be set here.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	bool Configure(const FImmutableAuthConfig& Config, FString& Error);

	/** True when a refresh token is stored, so RequestUser can restore the session. */
	UFUNCTION(BlueprintPure, Category = "Immutable|Auth")
	bool HasStoredSession() const;

	/** Opens the system browser to sign in. Returns false (with Error) if it could not start. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	bool Login(EImmutableAuthLoginMethod Method, const FString& Email, EImmutableAuthMarketingConsent Consent, FString& Error);

	/**
	 * Sign-in for platforms with no usable browser redirect (consoles): the player approves on a phone or PC. Fires
	 * OnDeviceCodeReady with the code to show, then OnLoginComplete when they approve, decline or it expires. The
	 * backend enables this per client (enable_device_code_grant_type): without it OnLoginComplete(false) carries the
	 * server's error. Returns false (with Error) only if Auth is not configured. CancelLogin stops it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	bool LoginWithDeviceCode(FString& Error);

	/** Like Login but returns the URL instead of opening it, for apps that open it themselves. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	bool BeginLogin(EImmutableAuthLoginMethod Method, const FString& Email, EImmutableAuthMarketingConsent Consent, FString& OutUrl, FString& Error);

	/** Forward every deep link the app receives. Links that are not the sign-in redirect are ignored. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	void HandleRedirect(const FString& Url);

	/** Drops the pending login without telling anyone. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	void CancelLogin();

	/** The player left the browser without finishing: cancels the pending login and fires OnLoginComplete(false, Cancelled). Android calls this itself; elsewhere call it if you can tell. Does nothing if no login is pending. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	void HandleLoginAbandoned();

	/** Returns the current user with fresh tokens, refreshing if needed. Result on OnUserReady. */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	void RequestUser();

	/**
	 * Clears the local session (and revokes the refresh token). Result on OnLogoutComplete, which reports the local
	 * logout only. With bEndBrowserSession the system browser is also sent to Immutable's logout page, so the next
	 * Login asks for credentials again (shared devices); it returns to LogoutRedirectUri if set. Whether that
	 * ends the single sign-on session server-side is unconfirmed.
	 */
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth")
	void Logout(bool bEndBrowserSession = false);

	/** The player's current tokens (refreshed if needed), or null on failure. C++ only. The pointer is valid during the callback. */
	void GetTokens(TFunction<void(const FImmutableAuthTokens* Tokens, EImmutableAuthError ErrorCode, const FString& Error)> Done);

	UPROPERTY(BlueprintAssignable, Category = "Immutable|Auth") FImmutableAuthDeviceCodeDelegate OnDeviceCodeReady;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Auth") FImmutableAuthUserDelegate OnLoginComplete;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Auth") FImmutableAuthUserDelegate OnUserReady;
	UPROPERTY(BlueprintAssignable, Category = "Immutable|Auth") FImmutableAuthStatusDelegate OnLogoutComplete;
	FImmutableAuthSessionChanged OnSessionChanged;

	// ---- For the ImmutableWallet plugin (C++ only). Null when not configured. Valid until Deinitialize. ----
	imtbl::passport::ITokenSource* GetTokenSource() const;
	imtbl::passport::IHttpClient* GetHttp() const;
	imtbl::passport::IScheduler* GetScheduler() const;

private:
	bool bLoginPending = false;
	int32 LoginSerial = 0;  // identifies the current login so a stale browser callback cannot cancel a newer one
	FString RedirectUri;
	FString LogoutRedirectUri;
	struct FPorts;
	struct FTokenForwarder;
	// TSharedPtr, not TUniquePtr: UHT's .gen.cpp instantiates this class's special members where these are
	// still incomplete types, and a shared pointer captures its deleter at MakeShared time.
	TSharedPtr<FPorts> Ports;
	TSharedPtr<FTokenForwarder> Forwarder;  // stable ITokenSource for the wallet, survives Configure replacing the client
	TSharedPtr<imtbl::passport::AuthClient> Client;
};
