#include "ImmutablePassportSubsystem.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "ImmutablePassportCore/Auth.h"
#include "ImmutablePassportCore/Wallet.h"
#include "ImmutablePassportSettings.h"
#include "UnrealPorts.h"

DEFINE_LOG_CATEGORY_STATIC(LogImmutablePassport, Log, All);

using namespace ImmutablePassportPlatform;

struct UImmutablePassportSubsystem::FPorts
{
	FUnrealClock Clock;
	FUnrealRandom Random;
	FUnrealHasher Hasher;
	FUnrealSecureStore Store;
	FUnrealHttpClient Http;
	FUnrealScheduler Scheduler;
};

namespace
{
FImmutablePassportUser ToBlueprint(const imtbl::passport::User& U)
{
	FImmutablePassportUser Out;
	Out.Sub = FromStd(U.sub);
	Out.Email = FromStd(U.email);
	Out.Nickname = FromStd(U.nickname);
	Out.Username = FromStd(U.username);
	Out.IdToken = FromStd(U.id_token);
	Out.AccessToken = FromStd(U.access_token);
	Out.bHasZkEvm = U.has_zkevm;
	Out.ZkEvmAddress = FromStd(U.zkevm_eth_address);
	return Out;
}

FString Describe(const imtbl::passport::Status& S) { return FromStd(S.message); }

FString MarketingString(EImmutablePassportMarketingConsent C)
{
	switch (C)
	{
	case EImmutablePassportMarketingConsent::OptedIn: return TEXT("opted_in");
	case EImmutablePassportMarketingConsent::Unsubscribed: return TEXT("unsubscribed");
	case EImmutablePassportMarketingConsent::Subscribed: return TEXT("subscribed");
	default: return FString();
	}
}

FString MethodString(EImmutablePassportLoginMethod M)
{
	switch (M)
	{
	case EImmutablePassportLoginMethod::Email: return TEXT("email");
	case EImmutablePassportLoginMethod::Google: return TEXT("google");
	case EImmutablePassportLoginMethod::Apple: return TEXT("apple");
	case EImmutablePassportLoginMethod::Facebook: return TEXT("facebook");
	default: return FString();
	}
}
} // namespace

UImmutablePassportSubsystem::UImmutablePassportSubsystem() = default;
UImmutablePassportSubsystem::~UImmutablePassportSubsystem() = default;

void UImmutablePassportSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	const UImmutablePassportSettings* Settings = GetDefault<UImmutablePassportSettings>();

	Ports = MakeShared<FPorts>();
	auto NewClient = MakeShared<imtbl::passport::AuthClient>(imtbl::passport::AuthClient::Deps{
		&Ports->Clock, &Ports->Random, &Ports->Hasher, &Ports->Store, &Ports->Http, &Ports->Scheduler});

	imtbl::passport::Config Config;
	Config.client_id = ToStd(Settings->ClientId);
	Config.redirect_uri = ToStd(Settings->RedirectUri);
	Config.logout_redirect_uri = ToStd(Settings->LogoutRedirectUri);
	if (!Settings->AuthenticationDomain.IsEmpty())
	{
		Config.authentication_domain = ToStd(Settings->AuthenticationDomain);
	}
	const imtbl::passport::Status Status = NewClient->Init(Config);
	if (!Status.ok())
	{
		UE_LOG(LogImmutablePassport, Warning, TEXT("Not configured: %s"), *Describe(Status));
		return;
	}
	Client = MoveTemp(NewClient);

	imtbl::passport::WalletConfig WalletConfig = Settings->Environment == EImmutablePassportEnvironment::Production
		? imtbl::passport::WalletConfig::Mainnet()
		: imtbl::passport::WalletConfig::Testnet();
	if (!Settings->RpcUrlOverride.IsEmpty()) { WalletConfig.rpc_url = ToStd(Settings->RpcUrlOverride); }
	if (!Settings->RelayerUrlOverride.IsEmpty()) { WalletConfig.relayer_url = ToStd(Settings->RelayerUrlOverride); }
	if (!Settings->ApiUrlOverride.IsEmpty()) { WalletConfig.api_url = ToStd(Settings->ApiUrlOverride); }
	if (!Settings->MagicTeeUrlOverride.IsEmpty()) { WalletConfig.tee_url = ToStd(Settings->MagicTeeUrlOverride); }
	if (!Settings->FeeTokenSymbol.IsEmpty()) { WalletConfig.fee_token_symbol = ToStd(Settings->FeeTokenSymbol); }
	WalletConfig.force_scw_deploy_before_message_signature = Settings->bForceDeployBeforeMessageSignature;
	std::string WhyInvalid;
	if (!WalletConfig.Valid(&WhyInvalid))
	{
		// Wallet calls will answer with an error that says so; sign-in still works.
		UE_LOG(LogImmutablePassport, Warning, TEXT("Wallet configuration is invalid: %s"), *FromStd(WhyInvalid));
	}
	Wallet = MakeShared<imtbl::passport::WalletClient>(
		imtbl::passport::WalletClient::Deps{&Ports->Scheduler, &Ports->Http, Client.Get()}, WalletConfig);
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
		OnConfirmationRequested.Broadcast(Request.is_transaction);
	});
	ImmutablePassportPlatform::SetRedirectTarget(this);
}

void UImmutablePassportSubsystem::RespondToConfirmation(bool bApproved)
{
	if (TFunction<void(bool)> Pending = MoveTemp(PendingConfirmation))
	{
		PendingConfirmation = nullptr;
		Pending(bApproved);
	}
}

void UImmutablePassportSubsystem::Deinitialize()
{
	ImmutablePassportPlatform::ClearRedirectTarget(this);
	PendingConfirmation = nullptr;
	Wallet.Reset();  // late HTTP and timer callbacks are ignored by the core
	Client.Reset();
	Ports.Reset();
	Super::Deinitialize();
}

bool UImmutablePassportSubsystem::HasStoredSession() const
{
	return Client.IsValid() && Client->HasStoredSession();
}

bool UImmutablePassportSubsystem::BeginLogin(EImmutablePassportLoginMethod Method, const FString& Email,
                                                   EImmutablePassportMarketingConsent Consent, FString& OutUrl, FString& Error)
{
	if (!Client)
	{
		Error = TEXT("Passport is not configured. Check Project Settings > Immutable Passport.");
		return false;
	}
	imtbl::passport::DirectLogin Direct;
	Direct.method = ToStd(MethodString(Method));
	Direct.email = ToStd(Email);
	Direct.marketing_consent = ToStd(MarketingString(Consent));
	std::string Url;
	const imtbl::passport::Status Status = Client->BeginLogin(Direct, &Url);
	if (!Status.ok())
	{
		Error = Describe(Status);
		return false;
	}
	OutUrl = FromStd(Url);
	bLoginPending = true;
	return true;
}

bool UImmutablePassportSubsystem::Login(EImmutablePassportLoginMethod Method, const FString& Email,
                                              EImmutablePassportMarketingConsent Consent, FString& Error)
{
	FString Url;
	if (!BeginLogin(Method, Email, Consent, Url, Error))
	{
		return false;
	}
	TWeakObjectPtr<UImmutablePassportSubsystem> Weak(this);
	const int32 Serial = ++LoginSerial;
	// Platform specifics (Custom Tab, system sign-in sheet, default browser) live in LoginPage.cpp.
	const FString LaunchError = ImmutablePassportPlatform::OpenLoginPage(
		Url, GetDefault<UImmutablePassportSettings>()->RedirectUri,
		[Weak](const FString& RedirectUrl)
		{
			if (UImmutablePassportSubsystem* Self = Weak.Get())
			{
				Self->HandleRedirect(RedirectUrl);
			}
		},
		[Weak, Serial]()
		{
			// A page from an earlier login closing late must not cancel the one that replaced it.
			if (UImmutablePassportSubsystem* Self = Weak.Get(); Self && Self->LoginSerial == Serial)
			{
				Self->HandleLoginAbandoned();
			}
		});
	if (!LaunchError.IsEmpty())
	{
		Client->CancelLogin();
		Error = TEXT("Could not open the browser: ") + LaunchError;
		return false;
	}
	return true;
}

bool UImmutablePassportSubsystem::LoginWithDeviceCode(FString& Error)
{
	if (!Client)
	{
		Error = TEXT("Passport is not configured. Check Project Settings > Immutable Passport.");
		return false;
	}
	bLoginPending = true;
	TWeakObjectPtr<UImmutablePassportSubsystem> Weak(this);
	Client->BeginDeviceLogin(
		[Weak](imtbl::passport::Status Status, imtbl::passport::DeviceCode Code)
		{
			UImmutablePassportSubsystem* Self = Weak.Get();
			if (!Self)
			{
				return;
			}
			if (!Status.ok())
			{
				Self->bLoginPending = false;
				Self->OnLoginComplete.Broadcast(false, Describe(Status), FImmutablePassportUser());
				return;
			}
			Self->OnDeviceCodeReady.Broadcast(FromStd(Code.user_code), FromStd(Code.verification_uri),
				FromStd(Code.verification_uri_complete), static_cast<int32>(Code.expires_in));
		},
		[Weak](imtbl::passport::UserResult Result)
		{
			if (UImmutablePassportSubsystem* Self = Weak.Get(); Self && Result.consumed)
			{
				Self->bLoginPending = false;
				Self->OnLoginComplete.Broadcast(Result.status.ok(), Describe(Result.status), ToBlueprint(Result.user));
			}
		});
	return true;
}

void UImmutablePassportSubsystem::HandleRedirect(const FString& Url)
{
	if (!Client)
	{
		return;
	}
	Client->CompleteLogin(ToStd(Url), [this](imtbl::passport::UserResult Result) {
		// Only a result that ended the login counts. Foreign links, duplicates and wrong-state redirects leave it pending.
		if (!Result.consumed)
		{
			return;
		}
		bLoginPending = false;
		ImmutablePassportPlatform::CloseLoginPage();
		OnLoginComplete.Broadcast(Result.status.ok(), Describe(Result.status), ToBlueprint(Result.user));
	});
}

void UImmutablePassportSubsystem::HandleLoginAbandoned()
{
	if (!bLoginPending)
	{
		return;
	}
	CancelLogin();
	OnLoginComplete.Broadcast(false, TEXT("The login was cancelled."), FImmutablePassportUser());
}

void UImmutablePassportSubsystem::CancelLogin()
{
	++LoginSerial;
	bLoginPending = false;
	ImmutablePassportPlatform::CloseLoginPage();
	if (Client)
	{
		Client->CancelLogin();
	}
}

void UImmutablePassportSubsystem::RequestUser()
{
	if (!Client)
	{
		OnUserReady.Broadcast(false, TEXT("Passport is not configured."), FImmutablePassportUser());
		return;
	}
	Client->GetUser([this](imtbl::passport::UserResult Result) {
		OnUserReady.Broadcast(Result.status.ok(), Describe(Result.status), ToBlueprint(Result.user));
	});
}

void UImmutablePassportSubsystem::Logout(bool bEndBrowserSession)
{
	if (!Client)
	{
		OnLogoutComplete.Broadcast(false, TEXT("Passport is not configured."));
		return;
	}
	ConnectedAddress.Empty();
	CancelLogin();
	const FString BrowserLogoutUrl = bEndBrowserSession ? FromStd(Client->LogoutUrl()) : FString();
	Client->Logout([this](imtbl::passport::Status Status) { OnLogoutComplete.Broadcast(Status.ok(), Describe(Status)); });
	if (!BrowserLogoutUrl.IsEmpty())
	{
		const UImmutablePassportSettings* Settings = GetDefault<UImmutablePassportSettings>();
		const FString Return = Settings->LogoutRedirectUri.IsEmpty() ? Settings->RedirectUri : Settings->LogoutRedirectUri;
		// The page only has to be shown and dismissed; nothing is waiting for its redirect.
		const FString Error = ImmutablePassportPlatform::OpenLoginPage(BrowserLogoutUrl, Return, [](const FString&) {}, []() {});
		if (!Error.IsEmpty())
		{
			UE_LOG(LogImmutablePassport, Warning, TEXT("Could not open the browser logout page: %s"), *Error);
		}
	}
}

int32 UImmutablePassportSubsystem::Submit(const FString& Method, const FString& ParamsJson, FImmutablePassportWalletCallback Callback)
{
	const int32 Id = NextRequestId++;
	// Answers always arrive on a later frame, so a caller has the RequestId before any event for it.
	auto Respond = [WeakThis = TWeakObjectPtr<UImmutablePassportSubsystem>(this), Id, Callback](bool bOk, FString ResultJson, int32 Code, FString Message)
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakThis, Id, Callback, bOk, ResultJson, Code, Message](float)
			{
				if (UImmutablePassportSubsystem* Self = WeakThis.Get())
				{
					Self->OnWalletResponse.Broadcast(Id, bOk, ResultJson, Code, Message);
					if (Callback.IsBound())
					{
						FImmutablePassportWalletResult Result;
						Result.bSuccess = bOk;
						Result.ResultJson = ResultJson;
						Result.ErrorCode = Code;
						Result.ErrorMessage = Message;
						Callback.Execute(Result);
					}
				}
				return false;
			}));
	};
	if (!Wallet)
	{
		Respond(false, FString(), -32603, TEXT("Passport is not configured."));
		return Id;
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	if (!ParamsJson.IsEmpty() && !imtbl::passport::Value::Parse(ToStd(ParamsJson), &Params))
	{
		Respond(false, FString(), -32602, TEXT("ParamsJson is not valid JSON."));
		return Id;
	}
	const bool bIsConnect = Method == TEXT("eth_requestAccounts");
	Wallet->Request(ToStd(Method), Params, [this, Respond, bIsConnect](imtbl::passport::RpcResult Result)
	{
		if (!Result.ok())
		{
			Respond(false, FString(), Result.error.code, FromStd(Result.error.message));
			return;
		}
		if (bIsConnect)
		{
			const imtbl::passport::Value::Array* Accounts = Result.result.AsArray();
			const std::string* First = (Accounts && !Accounts->empty()) ? (*Accounts)[0].AsString() : nullptr;
			ConnectedAddress = First ? FromStd(*First) : FString();
		}
		Respond(true, FromStd(Result.result.ToJson()), 0, FString());
	});
	return Id;
}

int32 UImmutablePassportSubsystem::WalletRequest(const FString& Method, const FString& ParamsJson)
{
	return Submit(Method, ParamsJson);
}

int32 UImmutablePassportSubsystem::WalletRequestWithCallback(const FString& Method, const FString& ParamsJson, FImmutablePassportWalletCallback Callback)
{
	return Submit(Method, ParamsJson, MoveTemp(Callback));
}

int32 UImmutablePassportSubsystem::ConnectWallet()
{
	return Submit(TEXT("eth_requestAccounts"), FString());
}

int32 UImmutablePassportSubsystem::SendTransaction(const FString& To, const FString& DataHex, const FString& ValueWei)
{
	imtbl::passport::Value Tx = imtbl::passport::Value::MakeObject();
	Tx.Set("to", ToStd(To));
	if (!DataHex.IsEmpty()) { Tx.Set("data", ToStd(DataHex)); }
	if (!ValueWei.IsEmpty()) { Tx.Set("value", ToStd(ValueWei)); }
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(Tx);
	return Submit(TEXT("eth_sendTransaction"), FromStd(Params.ToJson()));
}

int32 UImmutablePassportSubsystem::SignMessage(const FString& Message)
{
	if (ConnectedAddress.IsEmpty())
	{
		return Submit(TEXT("personal_sign"), FString());  // answers with the standard invalid-params error
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(Message));
	Params.Push(ToStd(ConnectedAddress));
	return Submit(TEXT("personal_sign"), FromStd(Params.ToJson()));
}

int32 UImmutablePassportSubsystem::SignTypedData(const FString& TypedDataJson)
{
	if (ConnectedAddress.IsEmpty())
	{
		return Submit(TEXT("eth_signTypedData_v4"), FString());
	}
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(ConnectedAddress));
	Params.Push(ToStd(TypedDataJson));  // the core accepts the payload as a JSON string
	return Submit(TEXT("eth_signTypedData_v4"), FromStd(Params.ToJson()));
}

int32 UImmutablePassportSubsystem::GetBalance(const FString& Address)
{
	const FString Target = Address.IsEmpty() ? ConnectedAddress : Address;
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(Target));
	return Submit(TEXT("eth_getBalance"), FromStd(Params.ToJson()));
}

int32 UImmutablePassportSubsystem::GetTransactionReceipt(const FString& TransactionHash)
{
	imtbl::passport::Value Params = imtbl::passport::Value::MakeArray();
	Params.Push(ToStd(TransactionHash));
	return Submit(TEXT("eth_getTransactionReceipt"), FromStd(Params.ToJson()));
}
