#pragma once

#include "CoreMinimal.h"
#include "ImmutableAuthSubsystem.h"
#include "Kismet/BlueprintAsyncActionBase.h"

#include "ImmutableAuthAsyncActions.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutableAuthUserSucceeded, const FImmutableAuthUser&, User);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutableAuthActionFailed, EImmutableAuthError, ErrorCode, const FString&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FImmutableAuthActionSucceeded);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FImmutableAuthCodeReady, const FString&, UserCode, const FString&, VerificationUri, const FString&, VerificationUriComplete);

/** Blueprint node: sign in with the browser. Failed also covers a player who closes the browser (ErrorCode Cancelled). */
UCLASS()
class IMMUTABLEAUTH_API UImmutableAuthLoginAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Login"))
	static UImmutableAuthLoginAction* Login(UObject* WorldContextObject, EImmutableAuthLoginMethod Method, const FString& Email, EImmutableAuthMarketingConsent Consent);

	UPROPERTY(BlueprintAssignable) FImmutableAuthUserSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutableAuthActionFailed Failed;

	virtual void Activate() override;

private:
	UFUNCTION()
	void HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User);
	void Finish();

	TWeakObjectPtr<UObject> WorldContext;
	EImmutableAuthLoginMethod Method = EImmutableAuthLoginMethod::Default;
	FString Email;
	EImmutableAuthMarketingConsent Consent = EImmutableAuthMarketingConsent::NotSet;
	TWeakObjectPtr<UImmutableAuthSubsystem> Subsystem;
};

/** Blueprint node: console sign-in. CodeReady fires first (show the code); then Success or Failed. */
UCLASS()
class IMMUTABLEAUTH_API UImmutableAuthDeviceLoginAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Login With Device Code"))
	static UImmutableAuthDeviceLoginAction* LoginWithDeviceCode(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable) FImmutableAuthCodeReady CodeReady;
	UPROPERTY(BlueprintAssignable) FImmutableAuthUserSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutableAuthActionFailed Failed;

	virtual void Activate() override;

private:
	UFUNCTION()
	void HandleCode(const FString& UserCode, const FString& VerificationUri, const FString& VerificationUriComplete, int32 ExpiresInSeconds);
	UFUNCTION()
	void HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User);
	void Finish();

	TWeakObjectPtr<UObject> WorldContext;
	TWeakObjectPtr<UImmutableAuthSubsystem> Subsystem;
};

/** Blueprint node: restore the session from the stored refresh token (call at startup). Failed with NotLoggedIn means show a sign-in button. */
UCLASS()
class IMMUTABLEAUTH_API UImmutableAuthRestoreAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Restore Session"))
	static UImmutableAuthRestoreAction* RestoreSession(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable) FImmutableAuthUserSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutableAuthActionFailed Failed;

	virtual void Activate() override;

private:
	UFUNCTION()
	void HandleReady(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User);
	void Finish();

	TWeakObjectPtr<UObject> WorldContext;
	TWeakObjectPtr<UImmutableAuthSubsystem> Subsystem;
};

/** Blueprint node: sign out. Success fires when the local session is cleared. */
UCLASS()
class IMMUTABLEAUTH_API UImmutableAuthLogoutAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Auth", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Immutable Logout"))
	static UImmutableAuthLogoutAction* Logout(UObject* WorldContextObject, bool bEndBrowserSession);

	UPROPERTY(BlueprintAssignable) FImmutableAuthActionSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutableAuthActionFailed Failed;

	virtual void Activate() override;

private:
	UFUNCTION()
	void HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error);
	void Finish();

	TWeakObjectPtr<UObject> WorldContext;
	bool bEndBrowserSession = false;
	TWeakObjectPtr<UImmutableAuthSubsystem> Subsystem;
};
