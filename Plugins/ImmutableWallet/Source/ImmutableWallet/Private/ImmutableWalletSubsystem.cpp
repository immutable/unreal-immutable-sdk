#include "ImmutableWalletSubsystem.h"

#include "HAL/PlatformProcess.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "ImmutableAuthSubsystem.h"
#include "ImmutableAuthCore/Value.h"
#include "ImmutableWalletCore/Wallet.h"
#include "ImmutableWalletSettings.h"
#include "Misc/App.h"
#include "WalletConv.h"

DEFINE_LOG_CATEGORY_STATIC(LogImmutableWallet, Log, All);

using namespace ImmutableWalletPlatform;

namespace
{
EImmutableWalletError ToError(int32 Code)
{
	switch (Code)
	{
	case 4001: return EImmutableWalletError::UserRejected;
	case 4100: return EImmutableWalletError::NotConnected;
	case 4200: return EImmutableWalletError::Unsupported;
	case -32003: return EImmutableWalletError::GuardianRejected;
	case -32602: return EImmutableWalletError::InvalidParams;
	case -32015: return EImmutableWalletError::Reverted;
	default: return EImmutableWalletError::Failed;
	}
}

FImmutableWalletResult Failure(EImmutableWalletError Error, int32 Code, const FString& Message)
{
	FImmutableWalletResult R;
	R.Error = Error;
	R.ErrorCode = Code;
	R.ErrorMessage = Message;
	return R;
}

FString TxParams(const FString& To, const FString& DataHex, const FString& ValueWei)
{
	imtbl::passport::Value Tx = imtbl::passport::Value::MakeObject();
	Tx.Set("to", ToStd(To));
	if (!DataHex.IsEmpty()) { Tx.Set("data", ToStd(DataHex)); }
	if (!ValueWei.IsEmpty()) { Tx.Set("value", ToStd(ValueWei)); }
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(Tx);
	return FromStd(Params.ToJson());
}

FString OneStringParam(const FString& S)
{
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(S));
	return FromStd(Params.ToJson());
}

const TCHAR* const kNotConfigured = TEXT("Immutable Wallet is not configured: needs the ImmutableAuth plugin configured and valid wallet settings.");
const TCHAR* const kNotConnected = TEXT("Wallet not connected. Sign in, then call ConnectWallet.");
} // namespace

UImmutableWalletSubsystem::UImmutableWalletSubsystem() = default;
UImmutableWalletSubsystem::~UImmutableWalletSubsystem() = default;

bool UImmutableWalletSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (IsRunningDedicatedServer() || IsRunningCommandlet())
	{
		return false;
	}
	return Super::ShouldCreateSubsystem(Outer);
}

void UImmutableWalletSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Auth is created first and destroyed after this subsystem.
	UImmutableAuthSubsystem* AuthSubsystem = Collection.InitializeDependency<UImmutableAuthSubsystem>();
	Auth = AuthSubsystem;
	if (AuthSubsystem)
	{
		SessionHandle = AuthSubsystem->OnSessionChanged.AddUObject(this, &UImmutableWalletSubsystem::HandleSessionChanged);
	}

	const UImmutableWalletSettings* Settings = GetDefault<UImmutableWalletSettings>();
	if (!Settings->bAutoInitialize)
	{
		return;
	}
	FImmutableWalletConfig Config;
	Config.Environment = Settings->Environment;
	Config.FeeTokenSymbol = Settings->FeeTokenSymbol;
	Config.bForceDeployBeforeMessageSignature = Settings->bForceDeployBeforeMessageSignature;
	Config.RpcUrlOverride = Settings->RpcUrlOverride;
	Config.RelayerUrlOverride = Settings->RelayerUrlOverride;
	Config.ApiUrlOverride = Settings->ApiUrlOverride;
	Config.MagicTeeUrlOverride = Settings->MagicTeeUrlOverride;
	Config.bUseHostedConfirmation = Settings->bUseHostedConfirmation;
	Config.PassportDomainOverride = Settings->PassportDomainOverride;
	FString Error;
	if (!Configure(Config, Error))
	{
		UE_LOG(LogImmutableWallet, Warning, TEXT("Not configured: %s"), *Error);
	}
}

bool UImmutableWalletSubsystem::Configure(const FImmutableWalletConfig& Config, FString& Error)
{
	UImmutableAuthSubsystem* AuthSubsystem = Auth.Get();
	if (!AuthSubsystem || !AuthSubsystem->GetTokenSource() || !AuthSubsystem->GetHttp() || !AuthSubsystem->GetScheduler())
	{
		Error = TEXT("The ImmutableAuth subsystem is not available.");
		return false;
	}
	if (PendingConfirmation)
	{
		PendingConfirmation(false);
		PendingConfirmation = nullptr;
	}
	Wallet.Reset();

	imtbl::passport::WalletConfig Core = Config.Environment == EImmutableWalletEnvironment::Production
		? imtbl::passport::WalletConfig::Mainnet()
		: imtbl::passport::WalletConfig::Testnet();
	if (!Config.RpcUrlOverride.IsEmpty()) { Core.rpc_url = ToStd(Config.RpcUrlOverride); }
	if (!Config.RelayerUrlOverride.IsEmpty()) { Core.relayer_url = ToStd(Config.RelayerUrlOverride); }
	if (!Config.ApiUrlOverride.IsEmpty()) { Core.api_url = ToStd(Config.ApiUrlOverride); }
	if (!Config.MagicTeeUrlOverride.IsEmpty()) { Core.tee_url = ToStd(Config.MagicTeeUrlOverride); }
	if (!Config.FeeTokenSymbol.IsEmpty()) { Core.fee_token_symbol = ToStd(Config.FeeTokenSymbol); }
	Core.force_scw_deploy_before_message_signature = Config.bForceDeployBeforeMessageSignature;
	if (!Config.PassportDomainOverride.IsEmpty()) { Core.passport_domain = ToStd(Config.PassportDomainOverride); }
	std::string WhyInvalid;
	if (!Core.Valid(&WhyInvalid))
	{
		Error = FString(TEXT("Invalid wallet configuration: ")) + FromStd(WhyInvalid);
		return false;
	}
	Wallet = MakeShared<imtbl::passport::WalletClient>(
		imtbl::passport::WalletClient::Deps{AuthSubsystem->GetScheduler(), AuthSubsystem->GetHttp(), AuthSubsystem->GetTokenSource()}, Core);
	if (Config.bUseHostedConfirmation)
	{
		// A plain browser launch: ASWebAuthenticationSession and Custom Tabs are for flows that redirect back, and this one is polled.
		Wallet->SetBrowserOpener([](const std::string& Url)
		{
			FString LaunchError;
			FPlatformProcess::LaunchURL(*FromStd(Url), nullptr, &LaunchError);
			return LaunchError.IsEmpty();
		});
	}
	// With hosted confirmation there is no in-game handler: one would let game code approve its own transactions.
	if (!Config.bUseHostedConfirmation)
	{
		Wallet->SetConfirmationHandler([this](const imtbl::passport::ConfirmationRequest& Request, std::function<void(bool)> Answer)
		{
			// No listener: keep the safe default and reject, rather than leave the request hanging.
			if (!OnConfirmationRequested.IsBound())
			{
				Answer(false);
				return;
			}
			if (PendingConfirmation)
			{
				PendingConfirmation(false);  // a newer request replaces one nobody answered
			}
			PendingConfirmation = [Answer = std::move(Answer)](bool bApproved) { Answer(bApproved); };
			OnConfirmationRequested.Broadcast(Request.is_transaction, FromStd(Request.summary));
		});
	}
	return true;
}

void UImmutableWalletSubsystem::CancelPendingConfirmation()
{
	if (Wallet)
	{
		Wallet->CancelPendingConfirmation();
	}
}

void UImmutableWalletSubsystem::RespondToConfirmation(bool bApproved)
{
	if (TFunction<void(bool)> Pending = MoveTemp(PendingConfirmation))
	{
		PendingConfirmation = nullptr;
		Pending(bApproved);
	}
}

void UImmutableWalletSubsystem::Deinitialize()
{
	if (UImmutableAuthSubsystem* AuthSubsystem = Auth.Get())
	{
		AuthSubsystem->OnSessionChanged.Remove(SessionHandle);
	}
	PendingConfirmation = nullptr;
	Wallet.Reset();  // late HTTP and timer callbacks are ignored by the core
	Super::Deinitialize();
}

void UImmutableWalletSubsystem::HandleSessionChanged()
{
	// A different user (or none) now: the old wallet address and any unanswered confirmation are not theirs.
	if (PendingConfirmation)
	{
		PendingConfirmation(false);
		PendingConfirmation = nullptr;
	}
	SetConnectedAddress(FString());
}

void UImmutableWalletSubsystem::SetConnectedAddress(const FString& Address)
{
	if (ConnectedAddress == Address)
	{
		return;
	}
	ConnectedAddress = Address;
	OnWalletStateChanged.Broadcast(!Address.IsEmpty(), Address);
}

void UImmutableWalletSubsystem::SubmitRaw(const FString& Method, const FString& ParamsJson, FRawCallback Done)
{
	// Answers always arrive on a later frame, so a caller has the RequestId before any event for it.
	auto Respond = [WeakThis = TWeakObjectPtr<UImmutableWalletSubsystem>(this), Done = MoveTemp(Done)](FImmutableWalletResult Result)
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakThis, Done, Result](float)
			{
				if (WeakThis.IsValid())
				{
					Done(Result);
				}
				return false;
			}));
	};
	if (!Wallet)
	{
		Respond(Failure(EImmutableWalletError::NotConfigured, -32603, kNotConfigured));
		return;
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	if (!ParamsJson.IsEmpty() && !imtbl::passport::Value::Parse(ToStd(ParamsJson), &Params))
	{
		Respond(Failure(EImmutableWalletError::InvalidParams, -32602, TEXT("ParamsJson is not valid JSON.")));
		return;
	}
	const bool bIsConnect = Method == TEXT("eth_requestAccounts");
	Wallet->Request(ToStd(Method), Params, [this, Respond, bIsConnect](imtbl::passport::RpcResult Result)
	{
		if (!Result.ok())
		{
			Respond(Failure(ToError(Result.error.code), Result.error.code, FromStd(Result.error.message)));
			return;
		}
		if (bIsConnect)
		{
			const imtbl::passport::Value::Array* Accounts = Result.result.AsArray();
			const std::string* First = (Accounts && !Accounts->empty()) ? (*Accounts)[0].AsString() : nullptr;
			SetConnectedAddress(First ? FromStd(*First) : FString());
		}
		FImmutableWalletResult Ok;
		Ok.bSuccess = true;
		Ok.ResultJson = FromStd(Result.result.ToJson());
		Respond(Ok);
	});
}

int32 UImmutableWalletSubsystem::Submit(const FString& Method, const FString& ParamsJson, FImmutableWalletCallback Callback)
{
	const int32 Id = NextRequestId++;
	SubmitRaw(Method, ParamsJson, [WeakThis = TWeakObjectPtr<UImmutableWalletSubsystem>(this), Id, Callback](const FImmutableWalletResult& R)
	{
		if (UImmutableWalletSubsystem* Self = WeakThis.Get())
		{
			Self->OnWalletResponse.Broadcast(Id, R.bSuccess, R.ResultJson, R.ErrorCode, R.ErrorMessage);
			Callback.ExecuteIfBound(R);
		}
	});
	return Id;
}

int32 UImmutableWalletSubsystem::WalletRequest(const FString& Method, const FString& ParamsJson)
{
	return Submit(Method, ParamsJson);
}

int32 UImmutableWalletSubsystem::WalletRequestWithCallback(const FString& Method, const FString& ParamsJson, FImmutableWalletCallback Callback)
{
	return Submit(Method, ParamsJson, MoveTemp(Callback));
}

int32 UImmutableWalletSubsystem::ConnectWallet()
{
	return Submit(TEXT("eth_requestAccounts"), FString());
}

int32 UImmutableWalletSubsystem::SendTransaction(const FString& To, const FString& DataHex, const FString& ValueWei)
{
	return Submit(TEXT("eth_sendTransaction"), TxParams(To, DataHex, ValueWei));
}

int32 UImmutableWalletSubsystem::SendTransactionWithCallback(const FString& To, const FString& DataHex, const FString& ValueWei, FImmutableWalletCallback Callback)
{
	return Submit(TEXT("eth_sendTransaction"), TxParams(To, DataHex, ValueWei), MoveTemp(Callback));
}

int32 UImmutableWalletSubsystem::SubmitFailure(int32 Code, const FString& Message, FImmutableWalletCallback Callback)
{
	// Same shape as any other answer: a later frame, and OnWalletResponse fires.
	const int32 Id = NextRequestId++;
	TWeakObjectPtr<UImmutableWalletSubsystem> WeakThis(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Id, Code, Message, Callback](float)
	{
		if (UImmutableWalletSubsystem* Self = WeakThis.Get())
		{
			Self->OnWalletResponse.Broadcast(Id, false, FString(), Code, Message);
			Callback.ExecuteIfBound(Failure(ToError(Code), Code, Message));
		}
		return false;
	}));
	return Id;
}

int32 UImmutableWalletSubsystem::SignMessage(const FString& Message)
{
	return SignMessageWithCallback(Message, FImmutableWalletCallback());
}

int32 UImmutableWalletSubsystem::SignMessageWithCallback(const FString& Message, FImmutableWalletCallback Callback)
{
	if (ConnectedAddress.IsEmpty())
	{
		return SubmitFailure(4100, kNotConnected, MoveTemp(Callback));
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(Message));
	Params.Push(ToStd(ConnectedAddress));
	return Submit(TEXT("personal_sign"), FromStd(Params.ToJson()), MoveTemp(Callback));
}

int32 UImmutableWalletSubsystem::SignTypedData(const FString& TypedDataJson)
{
	if (ConnectedAddress.IsEmpty())
	{
		return SubmitFailure(4100, kNotConnected, FImmutableWalletCallback());
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(ConnectedAddress));
	Params.Push(ToStd(TypedDataJson));  // the core accepts the payload as a JSON string
	return Submit(TEXT("eth_signTypedData_v4"), FromStd(Params.ToJson()));
}

int32 UImmutableWalletSubsystem::GetBalance(const FString& Address)
{
	return Submit(TEXT("eth_getBalance"), OneStringParam(Address.IsEmpty() ? ConnectedAddress : Address));
}

int32 UImmutableWalletSubsystem::GetTransactionReceipt(const FString& TransactionHash)
{
	return Submit(TEXT("eth_getTransactionReceipt"), OneStringParam(TransactionHash));
}

void UImmutableWalletSubsystem::WaitForTransactionReceipt(const FString& TransactionHash, float TimeoutSeconds, FImmutableWalletCallback Callback)
{
	const double Timeout = TimeoutSeconds > 0.f ? TimeoutSeconds : 120.0;
	PollReceipt(TransactionHash, FPlatformTime::Seconds() + Timeout,
		MakeShared<FRawCallback>([Callback](const FImmutableWalletResult& R) { Callback.ExecuteIfBound(R); }));
}

void UImmutableWalletSubsystem::PollReceipt(const FString& TransactionHash, double Deadline, TSharedRef<FRawCallback> Done)
{
	TWeakObjectPtr<UImmutableWalletSubsystem> WeakThis(this);
	SubmitRaw(TEXT("eth_getTransactionReceipt"), OneStringParam(TransactionHash),
		[WeakThis, TransactionHash, Deadline, Done](const FImmutableWalletResult& R)
		{
			UImmutableWalletSubsystem* Self = WeakThis.Get();
			if (!Self)
			{
				return;
			}
			if (!R.bSuccess)
			{
				(*Done)(R);  // an RPC failure ends the wait; the caller can retry
				return;
			}
			if (R.ResultJson == TEXT("null"))  // not mined yet
			{
				if (FPlatformTime::Seconds() >= Deadline)
				{
					(*Done)(Failure(EImmutableWalletError::Timeout, -32000, TEXT("Timed out waiting for the receipt. The transaction may still be mined.")));
					return;
				}
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, TransactionHash, Deadline, Done](float)
				{
					if (UImmutableWalletSubsystem* Again = WeakThis.Get())
					{
						Again->PollReceipt(TransactionHash, Deadline, Done);
					}
					return false;
				}), 2.0f);
				return;
			}
			imtbl::passport::Value Receipt;
			if (imtbl::passport::Value::Parse(ToStd(R.ResultJson), &Receipt))
			{
				const imtbl::passport::Value* Status = Receipt.Find("status");
				const std::string* S = Status ? Status->AsString() : nullptr;
				if (S && (*S == "0x0" || *S == "0x00" || *S == "0"))
				{
					FImmutableWalletResult Reverted = Failure(EImmutableWalletError::Reverted, -32015, TEXT("The transaction was mined but reverted."));
					Reverted.ResultJson = R.ResultJson;
					(*Done)(Reverted);
					return;
				}
			}
			(*Done)(R);
		});
}

void UImmutableWalletSubsystem::SendTransactionAndWait(const FString& To, const FString& DataHex, const FString& ValueWei,
                                                       float TimeoutSeconds, FImmutableWalletCallback Callback)
{
	TWeakObjectPtr<UImmutableWalletSubsystem> WeakThis(this);
	SubmitRaw(TEXT("eth_sendTransaction"), TxParams(To, DataHex, ValueWei),
		[WeakThis, TimeoutSeconds, Callback](const FImmutableWalletResult& Sent)
		{
			UImmutableWalletSubsystem* Self = WeakThis.Get();
			if (!Self)
			{
				return;
			}
			imtbl::passport::Value Hash;
			const std::string* HashText = nullptr;
			if (Sent.bSuccess && imtbl::passport::Value::Parse(ToStd(Sent.ResultJson), &Hash))
			{
				HashText = Hash.AsString();
			}
			if (!HashText)
			{
				Callback.ExecuteIfBound(Sent.bSuccess ? Failure(EImmutableWalletError::Failed, -32603, TEXT("The relayer did not return a transaction hash.")) : Sent);
				return;
			}
			Self->WaitForTransactionReceipt(FromStd(*HashText), TimeoutSeconds, Callback);
		});
}
