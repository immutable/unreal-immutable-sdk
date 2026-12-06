#include "ImmutableWalletAsyncActions.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
UImmutableWalletSubsystem* FindSubsystem(UObject* WorldContext)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UImmutableWalletSubsystem>() : nullptr;
}
} // namespace

UImmutableWalletAction* UImmutableWalletAction::Make(UObject* WorldContextObject, EKind Kind)
{
	UImmutableWalletAction* Action = NewObject<UImmutableWalletAction>();
	Action->WorldContext = WorldContextObject;
	Action->Kind = Kind;
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

UImmutableWalletAction* UImmutableWalletAction::ConnectWallet(UObject* WorldContextObject)
{
	return Make(WorldContextObject, EKind::Connect);
}

UImmutableWalletAction* UImmutableWalletAction::SendTransaction(UObject* WorldContextObject, const FString& To, const FString& DataHex, const FString& ValueWei)
{
	UImmutableWalletAction* Action = Make(WorldContextObject, EKind::Send);
	Action->A = To;
	Action->B = DataHex;
	Action->C = ValueWei;
	return Action;
}

UImmutableWalletAction* UImmutableWalletAction::SendTransactionAndWait(UObject* WorldContextObject, const FString& To, const FString& DataHex, const FString& ValueWei, float TimeoutSeconds)
{
	UImmutableWalletAction* Action = Make(WorldContextObject, EKind::SendAndWait);
	Action->A = To;
	Action->B = DataHex;
	Action->C = ValueWei;
	Action->TimeoutSeconds = TimeoutSeconds;
	return Action;
}

UImmutableWalletAction* UImmutableWalletAction::WaitForReceipt(UObject* WorldContextObject, const FString& TransactionHash, float TimeoutSeconds)
{
	UImmutableWalletAction* Action = Make(WorldContextObject, EKind::WaitForReceipt);
	Action->A = TransactionHash;
	Action->TimeoutSeconds = TimeoutSeconds;
	return Action;
}

UImmutableWalletAction* UImmutableWalletAction::SignMessage(UObject* WorldContextObject, const FString& Message)
{
	UImmutableWalletAction* Action = Make(WorldContextObject, EKind::Sign);
	Action->A = Message;
	return Action;
}

UImmutableWalletAction* UImmutableWalletAction::WalletRequest(UObject* WorldContextObject, const FString& Method, const FString& ParamsJson)
{
	UImmutableWalletAction* Action = Make(WorldContextObject, EKind::Raw);
	Action->A = Method;
	Action->B = ParamsJson;
	return Action;
}

void UImmutableWalletAction::Complete(const FImmutableWalletResult& Result)
{
	if (Result.bSuccess)
	{
		Success.Broadcast(Result.ResultJson);
	}
	else
	{
		Failed.Broadcast(Result.Error, Result.ErrorCode, Result.ErrorMessage);
	}
	SetReadyToDestroy();
}

void UImmutableWalletAction::Activate()
{
	UImmutableWalletSubsystem* Wallet = FindSubsystem(WorldContext.Get());
	if (!Wallet)
	{
		Failed.Broadcast(EImmutableWalletError::NotConfigured, -32603, TEXT("Immutable Wallet is not available (no game instance, or it is disabled on this platform)."));
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<UImmutableWalletAction> Weak(this);
	FImmutableWalletCallback Done = FImmutableWalletCallback::CreateLambda([Weak](const FImmutableWalletResult& Result)
	{
		if (UImmutableWalletAction* Self = Weak.Get())
		{
			Self->Complete(Result);
		}
	});
	switch (Kind)
	{
	case EKind::Connect:
		Wallet->WalletRequestWithCallback(TEXT("eth_requestAccounts"), FString(), MoveTemp(Done));
		break;
	case EKind::Send:
		Wallet->SendTransactionWithCallback(A, B, C, MoveTemp(Done));
		break;
	case EKind::SendAndWait:
		Wallet->SendTransactionAndWait(A, B, C, TimeoutSeconds, MoveTemp(Done));
		break;
	case EKind::WaitForReceipt:
		Wallet->WaitForTransactionReceipt(A, TimeoutSeconds, MoveTemp(Done));
		break;
	case EKind::Sign:
		Wallet->SignMessageWithCallback(A, MoveTemp(Done));
		break;
	case EKind::Raw:
		Wallet->WalletRequestWithCallback(A, B, MoveTemp(Done));
		break;
	}
}
