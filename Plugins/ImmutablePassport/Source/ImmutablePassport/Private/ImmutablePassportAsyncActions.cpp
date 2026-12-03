#include "ImmutablePassportAsyncActions.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
UImmutablePassportSubsystem* FindSubsystem(UObject* WorldContext)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UImmutablePassportSubsystem>() : nullptr;
}
} // namespace

UImmutablePassportLoginAction* UImmutablePassportLoginAction::Login(UObject* WorldContextObject, EImmutablePassportLoginMethod Method,
                                                                    const FString& Email, EImmutablePassportMarketingConsent Consent)
{
	UImmutablePassportLoginAction* Action = NewObject<UImmutablePassportLoginAction>();
	Action->WorldContext = WorldContextObject;
	Action->Method = Method;
	Action->Email = Email;
	Action->Consent = Consent;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutablePassportLoginAction::Activate()
{
	UImmutablePassportSubsystem* Passport = FindSubsystem(WorldContext.Get());
	if (!Passport)
	{
		Failed.Broadcast(TEXT("Passport is not available (no game instance)."));
		SetReadyToDestroy();
		return;
	}
	Subsystem = Passport;
	Passport->OnLoginComplete.AddDynamic(this, &UImmutablePassportLoginAction::HandleComplete);
	FString Error;
	if (!Passport->Login(Method, Email, Consent, Error))
	{
		Finish();
		Failed.Broadcast(Error);
		SetReadyToDestroy();
	}
}

void UImmutablePassportLoginAction::HandleComplete(bool bSuccess, const FString& Error, const FImmutablePassportUser& User)
{
	Finish();
	if (bSuccess)
	{
		Success.Broadcast(User);
	}
	else
	{
		Failed.Broadcast(Error);
	}
	SetReadyToDestroy();
}

void UImmutablePassportLoginAction::Finish()
{
	if (UImmutablePassportSubsystem* Passport = Subsystem.Get())
	{
		Passport->OnLoginComplete.RemoveDynamic(this, &UImmutablePassportLoginAction::HandleComplete);
	}
}

UImmutablePassportWalletAction* UImmutablePassportWalletAction::WalletRequest(UObject* WorldContextObject, const FString& Method, const FString& ParamsJson)
{
	UImmutablePassportWalletAction* Action = NewObject<UImmutablePassportWalletAction>();
	Action->WorldContext = WorldContextObject;
	Action->Method = Method;
	Action->ParamsJson = ParamsJson;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutablePassportWalletAction::Activate()
{
	UImmutablePassportSubsystem* Passport = FindSubsystem(WorldContext.Get());
	if (!Passport)
	{
		Failed.Broadcast(-32603, TEXT("Passport is not available (no game instance)."));
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<UImmutablePassportWalletAction> Weak(this);
	Passport->WalletRequestWithCallback(Method, ParamsJson, FImmutablePassportWalletCallback::CreateLambda(
		[Weak](const FImmutablePassportWalletResult& Result)
		{
			UImmutablePassportWalletAction* Self = Weak.Get();
			if (!Self)
			{
				return;
			}
			if (Result.bSuccess)
			{
				Self->Success.Broadcast(Result.ResultJson);
			}
			else
			{
				Self->Failed.Broadcast(Result.ErrorCode, Result.ErrorMessage);
			}
			Self->SetReadyToDestroy();
		}));
}
