#pragma once

#include "CoreMinimal.h"
#include "ImmutablePassportSubsystem.h"
#include "Kismet/BlueprintAsyncActionBase.h"

#include "ImmutablePassportAsyncActions.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutablePassportLoginSucceeded, const FImmutablePassportUser&, User);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutablePassportActionFailed, const FString&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FImmutablePassportWalletSucceeded, const FString&, ResultJson);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FImmutablePassportWalletFailed, int32, ErrorCode, const FString&, ErrorMessage);

/** Blueprint node: sign in, with Success / Failed exec pins. Failed also covers a player who closes the browser. */
UCLASS()
class IMMUTABLEPASSPORT_API UImmutablePassportLoginAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Passport Login"))
	static UImmutablePassportLoginAction* Login(UObject* WorldContextObject, EImmutablePassportLoginMethod Method, const FString& Email, EImmutablePassportMarketingConsent Consent);

	UPROPERTY(BlueprintAssignable) FImmutablePassportLoginSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutablePassportActionFailed Failed;

	virtual void Activate() override;

private:
	UFUNCTION()
	void HandleComplete(bool bSuccess, const FString& Error, const FImmutablePassportUser& User);
	void Finish();

	TWeakObjectPtr<UObject> WorldContext;
	EImmutablePassportLoginMethod Method = EImmutablePassportLoginMethod::Default;
	FString Email;
	EImmutablePassportMarketingConsent Consent = EImmutablePassportMarketingConsent::NotSet;
	TWeakObjectPtr<UImmutablePassportSubsystem> Subsystem;
};

/** Blueprint node: one wallet request (e.g. eth_sendTransaction), with Success / Failed exec pins. */
UCLASS()
class IMMUTABLEPASSPORT_API UImmutablePassportWalletAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Immutable|Passport|Wallet", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Passport Wallet Request"))
	static UImmutablePassportWalletAction* WalletRequest(UObject* WorldContextObject, const FString& Method, const FString& ParamsJson);

	UPROPERTY(BlueprintAssignable) FImmutablePassportWalletSucceeded Success;
	UPROPERTY(BlueprintAssignable) FImmutablePassportWalletFailed Failed;

	virtual void Activate() override;

private:
	TWeakObjectPtr<UObject> WorldContext;
	FString Method;
	FString ParamsJson;
};
