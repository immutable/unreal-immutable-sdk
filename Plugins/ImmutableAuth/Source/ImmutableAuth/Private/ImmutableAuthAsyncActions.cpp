#include "ImmutableAuthAsyncActions.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
UImmutableAuthSubsystem* FindSubsystem(UObject* WorldContext)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UImmutableAuthSubsystem>() : nullptr;
}
const TCHAR* const kUnavailable = TEXT("Immutable Auth is not available (no game instance, or it is disabled on this platform).");
} // namespace

// ---- Login ----

UImmutableAuthLoginAction* UImmutableAuthLoginAction::Login(UObject* WorldContextObject, EImmutableAuthLoginMethod Method,
                                                            const FString& Email, EImmutableAuthMarketingConsent Consent)
{
	UImmutableAuthLoginAction* Action = NewObject<UImmutableAuthLoginAction>();
	Action->WorldContext = WorldContextObject;
	Action->Method = Method;
	Action->Email = Email;
	Action->Consent = Consent;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutableAuthLoginAction::Activate()
{
	UImmutableAuthSubsystem* Auth = FindSubsystem(WorldContext.Get());
	if (!Auth)
	{
		Failed.Broadcast(EImmutableAuthError::NotConfigured, kUnavailable);
		SetReadyToDestroy();
		return;
	}
	Subsystem = Auth;
	Auth->OnLoginComplete.AddDynamic(this, &UImmutableAuthLoginAction::HandleComplete);
	FString Error;
	if (!Auth->Login(Method, Email, Consent, Error))
	{
		Finish();
		Failed.Broadcast(Auth->IsConfigured() ? EImmutableAuthError::Unknown : EImmutableAuthError::NotConfigured, Error);
		SetReadyToDestroy();
	}
}

void UImmutableAuthLoginAction::HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User)
{
	Finish();
	if (bSuccess)
	{
		Success.Broadcast(User);
	}
	else
	{
		Failed.Broadcast(ErrorCode, Error);
	}
	SetReadyToDestroy();
}

void UImmutableAuthLoginAction::Finish()
{
	if (UImmutableAuthSubsystem* Auth = Subsystem.Get())
	{
		Auth->OnLoginComplete.RemoveDynamic(this, &UImmutableAuthLoginAction::HandleComplete);
	}
}

// ---- Device login ----

UImmutableAuthDeviceLoginAction* UImmutableAuthDeviceLoginAction::LoginWithDeviceCode(UObject* WorldContextObject)
{
	UImmutableAuthDeviceLoginAction* Action = NewObject<UImmutableAuthDeviceLoginAction>();
	Action->WorldContext = WorldContextObject;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutableAuthDeviceLoginAction::Activate()
{
	UImmutableAuthSubsystem* Auth = FindSubsystem(WorldContext.Get());
	if (!Auth)
	{
		Failed.Broadcast(EImmutableAuthError::NotConfigured, kUnavailable);
		SetReadyToDestroy();
		return;
	}
	Subsystem = Auth;
	Auth->OnDeviceCodeReady.AddDynamic(this, &UImmutableAuthDeviceLoginAction::HandleCode);
	Auth->OnLoginComplete.AddDynamic(this, &UImmutableAuthDeviceLoginAction::HandleComplete);
	FString Error;
	if (!Auth->LoginWithDeviceCode(Error))
	{
		Finish();
		Failed.Broadcast(EImmutableAuthError::NotConfigured, Error);
		SetReadyToDestroy();
	}
}

void UImmutableAuthDeviceLoginAction::HandleCode(const FString& UserCode, const FString& VerificationUri, const FString& VerificationUriComplete, int32)
{
	CodeReady.Broadcast(UserCode, VerificationUri, VerificationUriComplete);
}

void UImmutableAuthDeviceLoginAction::HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User)
{
	Finish();
	if (bSuccess)
	{
		Success.Broadcast(User);
	}
	else
	{
		Failed.Broadcast(ErrorCode, Error);
	}
	SetReadyToDestroy();
}

void UImmutableAuthDeviceLoginAction::Finish()
{
	if (UImmutableAuthSubsystem* Auth = Subsystem.Get())
	{
		Auth->OnDeviceCodeReady.RemoveDynamic(this, &UImmutableAuthDeviceLoginAction::HandleCode);
		Auth->OnLoginComplete.RemoveDynamic(this, &UImmutableAuthDeviceLoginAction::HandleComplete);
	}
}

// ---- Restore session ----

UImmutableAuthRestoreAction* UImmutableAuthRestoreAction::RestoreSession(UObject* WorldContextObject)
{
	UImmutableAuthRestoreAction* Action = NewObject<UImmutableAuthRestoreAction>();
	Action->WorldContext = WorldContextObject;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutableAuthRestoreAction::Activate()
{
	UImmutableAuthSubsystem* Auth = FindSubsystem(WorldContext.Get());
	if (!Auth)
	{
		Failed.Broadcast(EImmutableAuthError::NotConfigured, kUnavailable);
		SetReadyToDestroy();
		return;
	}
	if (!Auth->HasStoredSession())
	{
		Failed.Broadcast(Auth->IsConfigured() ? EImmutableAuthError::NotLoggedIn : EImmutableAuthError::NotConfigured, TEXT("No stored session."));
		SetReadyToDestroy();
		return;
	}
	Subsystem = Auth;
	Auth->OnUserReady.AddDynamic(this, &UImmutableAuthRestoreAction::HandleReady);
	Auth->RequestUser();
}

void UImmutableAuthRestoreAction::HandleReady(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error, const FImmutableAuthUser& User)
{
	Finish();
	if (bSuccess)
	{
		Success.Broadcast(User);
	}
	else
	{
		Failed.Broadcast(ErrorCode, Error);
	}
	SetReadyToDestroy();
}

void UImmutableAuthRestoreAction::Finish()
{
	if (UImmutableAuthSubsystem* Auth = Subsystem.Get())
	{
		Auth->OnUserReady.RemoveDynamic(this, &UImmutableAuthRestoreAction::HandleReady);
	}
}

// ---- Logout ----

UImmutableAuthLogoutAction* UImmutableAuthLogoutAction::Logout(UObject* WorldContextObject, bool bEndBrowserSession)
{
	UImmutableAuthLogoutAction* Action = NewObject<UImmutableAuthLogoutAction>();
	Action->WorldContext = WorldContextObject;
	Action->bEndBrowserSession = bEndBrowserSession;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void UImmutableAuthLogoutAction::Activate()
{
	UImmutableAuthSubsystem* Auth = FindSubsystem(WorldContext.Get());
	if (!Auth)
	{
		Failed.Broadcast(EImmutableAuthError::NotConfigured, kUnavailable);
		SetReadyToDestroy();
		return;
	}
	Subsystem = Auth;
	Auth->OnLogoutComplete.AddDynamic(this, &UImmutableAuthLogoutAction::HandleComplete);
	Auth->Logout(bEndBrowserSession);
}

void UImmutableAuthLogoutAction::HandleComplete(bool bSuccess, EImmutableAuthError ErrorCode, const FString& Error)
{
	Finish();
	if (bSuccess)
	{
		Success.Broadcast();
	}
	else
	{
		Failed.Broadcast(ErrorCode, Error);
	}
	SetReadyToDestroy();
}

void UImmutableAuthLogoutAction::Finish()
{
	if (UImmutableAuthSubsystem* Auth = Subsystem.Get())
	{
		Auth->OnLogoutComplete.RemoveDynamic(this, &UImmutableAuthLogoutAction::HandleComplete);
	}
}
