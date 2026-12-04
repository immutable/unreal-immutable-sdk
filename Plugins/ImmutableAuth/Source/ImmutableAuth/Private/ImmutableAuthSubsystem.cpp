#include "ImmutableAuthSubsystem.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "DesktopRedirect.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "ImmutableAuthCore/Url.h"
#include "ImmutableAuthCore/Auth.h"
#include "ImmutableAuthSettings.h"
#include "Misc/App.h"
#include "UnrealPorts.h"

DEFINE_LOG_CATEGORY_STATIC(LogImmutableAuth, Log, All);

using namespace ImmutableAuthPlatform;

struct UImmutableAuthSubsystem::FPorts
{
	FUnrealClock Clock;
	FUnrealRandom Random;
	FUnrealHasher Hasher;
	FUnrealSecureStore Store;
	FUnrealHttpClient Http;
	FUnrealScheduler Scheduler;
};

// What the wallet holds instead of the AuthClient itself: Configure may replace the client, this object stays.
struct UImmutableAuthSubsystem::FTokenForwarder final : public imtbl::passport::ITokenSource
{
	TSharedPtr<imtbl::passport::AuthClient>* Client = nullptr;

	void GetUser(std::function<void(imtbl::passport::UserResult)> Done) override
	{
		if (!Client || !Client->IsValid())
		{
			Done(NotConfigured());
			return;
		}
		(*Client)->GetUser(std::move(Done));
	}
	void RefreshUser(std::function<void(imtbl::passport::UserResult)> Done) override
	{
		if (!Client || !Client->IsValid())
		{
			Done(NotConfigured());
			return;
		}
		(*Client)->RefreshUser(std::move(Done));
	}

private:
	static imtbl::passport::UserResult NotConfigured()
	{
		imtbl::passport::UserResult R;
		R.status.code = imtbl::passport::ErrorCode::kNotLoggedIn;
		R.status.message = "Immutable Auth is not configured";
		return R;
	}
};

namespace
{
const TCHAR* const kNotConfigured = TEXT("Immutable Auth is not configured. Check Project Settings > Immutable Auth, or call Configure.");

FImmutableAuthUser ToBlueprint(const imtbl::passport::User& U)
{
	FImmutableAuthUser Out;
	Out.Sub = FromStd(U.sub);
	Out.Email = FromStd(U.email);
	Out.Nickname = FromStd(U.nickname);
	Out.Username = FromStd(U.username);
	Out.bHasZkEvm = U.has_zkevm;
	Out.ZkEvmAddress = FromStd(U.zkevm_eth_address);
	return Out;
}

FString Describe(const imtbl::passport::Status& S) { return FromStd(S.message); }

EImmutableAuthError ToError(const imtbl::passport::Status& S)
{
	using imtbl::passport::ErrorCode;
	switch (S.code)
	{
	case ErrorCode::kNone: return EImmutableAuthError::None;
	case ErrorCode::kInvalidConfig: return EImmutableAuthError::NotConfigured;
	case ErrorCode::kInvalidArgument: return EImmutableAuthError::InvalidArgument;
	case ErrorCode::kAccessDenied: return EImmutableAuthError::AccessDenied;
	case ErrorCode::kNetwork: return EImmutableAuthError::Network;
	case ErrorCode::kServer: return EImmutableAuthError::Server;
	case ErrorCode::kInvalidResponse: return EImmutableAuthError::InvalidResponse;
	case ErrorCode::kNotLoggedIn: return EImmutableAuthError::NotLoggedIn;
	case ErrorCode::kSessionExpired: return EImmutableAuthError::SessionExpired;
	case ErrorCode::kSecureStore: return EImmutableAuthError::SecureStore;
	default: return EImmutableAuthError::Unknown;
	}
}

FString MarketingString(EImmutableAuthMarketingConsent C)
{
	switch (C)
	{
	case EImmutableAuthMarketingConsent::OptedIn: return TEXT("opted_in");
	case EImmutableAuthMarketingConsent::Unsubscribed: return TEXT("unsubscribed");
	case EImmutableAuthMarketingConsent::Subscribed: return TEXT("subscribed");
	default: return FString();
	}
}

FString MethodString(EImmutableAuthLoginMethod M)
{
	switch (M)
	{
	case EImmutableAuthLoginMethod::Email: return TEXT("email");
	case EImmutableAuthLoginMethod::Google: return TEXT("google");
	case EImmutableAuthLoginMethod::Apple: return TEXT("apple");
	case EImmutableAuthLoginMethod::Facebook: return TEXT("facebook");
	default: return FString();
	}
}
} // namespace

UImmutableAuthSubsystem::UImmutableAuthSubsystem() = default;
UImmutableAuthSubsystem::~UImmutableAuthSubsystem() = default;

bool UImmutableAuthSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Sign-in needs a player and a browser: never on a dedicated server, never while cooking or running a commandlet.
	if (IsRunningDedicatedServer() || IsRunningCommandlet())
	{
		return false;
	}
	return Super::ShouldCreateSubsystem(Outer);
}

void UImmutableAuthSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Ports = MakeShared<FPorts>();
	Forwarder = MakeShared<FTokenForwarder>();
	Forwarder->Client = &Client;
	ImmutableAuthPlatform::SetRedirectTarget(this);

	const UImmutableAuthSettings* Settings = GetDefault<UImmutableAuthSettings>();
	if (!Settings->bAutoInitialize)
	{
		return;
	}
	FImmutableAuthConfig Config;
	Config.ClientId = Settings->ClientId;
	Config.RedirectUri = Settings->RedirectUri;
	Config.LogoutRedirectUri = Settings->LogoutRedirectUri;
	Config.AuthenticationDomain = Settings->AuthenticationDomain;
	Config.bRegisterProtocolHandler = Settings->bRegisterProtocolHandler;
	FString Error;
	if (!Configure(Config, Error))
	{
		UE_LOG(LogImmutableAuth, Warning, TEXT("Not configured: %s"), *Error);
	}
}

bool UImmutableAuthSubsystem::Configure(const FImmutableAuthConfig& Config, FString& Error)
{
	if (!Ports)
	{
		Error = TEXT("Immutable Auth is not initialized yet.");
		return false;
	}
	CancelLogin();
	Client.Reset();

	auto NewClient = MakeShared<imtbl::passport::AuthClient>(imtbl::passport::AuthClient::Deps{
		&Ports->Clock, &Ports->Random, &Ports->Hasher, &Ports->Store, &Ports->Http, &Ports->Scheduler});
	imtbl::passport::Config Core;
	Core.client_id = ToStd(Config.ClientId);
	Core.redirect_uri = ToStd(Config.RedirectUri);
	Core.logout_redirect_uri = ToStd(Config.LogoutRedirectUri);
	if (!Config.AuthenticationDomain.IsEmpty())
	{
		Core.authentication_domain = ToStd(Config.AuthenticationDomain);
	}
	const imtbl::passport::Status Status = NewClient->Init(Core);
	if (!Status.ok())
	{
		Error = Describe(Status);
		return false;
	}
	Client = MoveTemp(NewClient);
	RedirectUri = Config.RedirectUri;
	LogoutRedirectUri = Config.LogoutRedirectUri;
#if !PLATFORM_ANDROID && !PLATFORM_APPLE
	StopRedirectSpool();
	std::string Scheme;
	if (imtbl::passport::ParseCustomSchemeRedirect(ToStd(RedirectUri), &Scheme))
	{
		if (Config.bRegisterProtocolHandler)
		{
			const FString Why = RegisterProtocolHandler(FromStd(Scheme));
			if (!Why.IsEmpty())
			{
				UE_LOG(LogImmutableAuth, Warning, TEXT("Could not register the %s:// handler: %s"), *FromStd(Scheme), *Why);
			}
		}
		// Another game instance is running: it gets the redirect, this launch was only the OS handler.
		if (SpoolLaunchRedirect(RedirectUri))
		{
			FPlatformMisc::RequestExit(true);
		}
		TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
		StartRedirectSpool([Weak](const FString& Url) {
			if (UImmutableAuthSubsystem* Self = Weak.Get())
			{
				Self->HandleRedirect(Url);
			}
		});
	}
#endif
	return true;
}

void UImmutableAuthSubsystem::Deinitialize()
{
	ImmutableAuthPlatform::ClearRedirectTarget(this);
#if !PLATFORM_ANDROID && !PLATFORM_APPLE
	StopRedirectSpool();
#endif
	CloseLoginPage();
	Client.Reset();  // late HTTP and timer callbacks are ignored by the core
	Forwarder.Reset();
	Ports.Reset();
	Super::Deinitialize();
}

imtbl::passport::ITokenSource* UImmutableAuthSubsystem::GetTokenSource() const { return Forwarder.Get(); }
imtbl::passport::IHttpClient* UImmutableAuthSubsystem::GetHttp() const { return Ports ? &Ports->Http : nullptr; }
imtbl::passport::IScheduler* UImmutableAuthSubsystem::GetScheduler() const { return Ports ? &Ports->Scheduler : nullptr; }

bool UImmutableAuthSubsystem::HasStoredSession() const
{
	return Client.IsValid() && Client->HasStoredSession();
}

bool UImmutableAuthSubsystem::BeginLogin(EImmutableAuthLoginMethod Method, const FString& Email,
                                         EImmutableAuthMarketingConsent Consent, FString& OutUrl, FString& Error)
{
	if (!Client)
	{
		Error = kNotConfigured;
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

bool UImmutableAuthSubsystem::Login(EImmutableAuthLoginMethod Method, const FString& Email,
                                    EImmutableAuthMarketingConsent Consent, FString& Error)
{
	FString Url;
	if (!BeginLogin(Method, Email, Consent, Url, Error))
	{
		return false;
	}
	TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
	const int32 Serial = ++LoginSerial;
	// Platform specifics (Custom Tab, system sign-in sheet, default browser) live in LoginPage.cpp.
	const FString LaunchError = ImmutableAuthPlatform::OpenLoginPage(
		Url, RedirectUri,
		[Weak](const FString& RedirectUrl)
		{
			if (UImmutableAuthSubsystem* Self = Weak.Get())
			{
				Self->HandleRedirect(RedirectUrl);
			}
		},
		[Weak, Serial]()
		{
			// A page from an earlier login closing late must not cancel the one that replaced it.
			if (UImmutableAuthSubsystem* Self = Weak.Get(); Self && Self->LoginSerial == Serial)
			{
				Self->HandleLoginAbandoned();
			}
		});
	if (!LaunchError.IsEmpty())
	{
		CancelLogin();
		Error = TEXT("Could not open the browser: ") + LaunchError;
		return false;
	}
	return true;
}

bool UImmutableAuthSubsystem::LoginWithDeviceCode(FString& Error)
{
	if (!Client)
	{
		Error = kNotConfigured;
		return false;
	}
	++LoginSerial;
	const int32 Serial = LoginSerial;
	bLoginPending = true;
	TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
	Client->BeginDeviceLogin(
		[Weak, Serial](imtbl::passport::Status Status, imtbl::passport::DeviceCode Code)
		{
			UImmutableAuthSubsystem* Self = Weak.Get();
			if (!Self || Self->LoginSerial != Serial)
			{
				return;
			}
			if (!Status.ok())
			{
				Self->bLoginPending = false;
				Self->OnLoginComplete.Broadcast(false, ToError(Status), Describe(Status), FImmutableAuthUser());
				return;
			}
			Self->OnDeviceCodeReady.Broadcast(FromStd(Code.user_code), FromStd(Code.verification_uri),
				FromStd(Code.verification_uri_complete), static_cast<int32>(Code.expires_in));
		},
		[Weak, Serial](imtbl::passport::UserResult Result)
		{
			UImmutableAuthSubsystem* Self = Weak.Get();
			if (!Self || Self->LoginSerial != Serial || !Result.consumed)
			{
				return;
			}
			Self->bLoginPending = false;
			if (Result.status.ok())
			{
				Self->OnSessionChanged.Broadcast();
			}
			Self->OnLoginComplete.Broadcast(Result.status.ok(), ToError(Result.status), Describe(Result.status), ToBlueprint(Result.user));
		});
	return true;
}

void UImmutableAuthSubsystem::HandleRedirect(const FString& Url)
{
	if (!Client)
	{
		return;
	}
	TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
	Client->CompleteLogin(ToStd(Url), [Weak](imtbl::passport::UserResult Result) {
		UImmutableAuthSubsystem* Self = Weak.Get();
		// Only a result that ended the login counts. Foreign links, duplicates and wrong-state redirects leave it pending.
		if (!Self || !Result.consumed)
		{
			return;
		}
		Self->bLoginPending = false;
		CloseLoginPage();
		if (Result.status.ok())
		{
			Self->OnSessionChanged.Broadcast();
		}
		Self->OnLoginComplete.Broadcast(Result.status.ok(), ToError(Result.status), Describe(Result.status), ToBlueprint(Result.user));
	});
}

void UImmutableAuthSubsystem::HandleLoginAbandoned()
{
	if (!bLoginPending)
	{
		return;
	}
	CancelLogin();
	OnLoginComplete.Broadcast(false, EImmutableAuthError::Cancelled, TEXT("The login was cancelled."), FImmutableAuthUser());
}

void UImmutableAuthSubsystem::CancelLogin()
{
	++LoginSerial;
	bLoginPending = false;
	CloseLoginPage();
	if (Client)
	{
		Client->CancelLogin();
	}
}

void UImmutableAuthSubsystem::RequestUser()
{
	if (!Client)
	{
		OnUserReady.Broadcast(false, EImmutableAuthError::NotConfigured, kNotConfigured, FImmutableAuthUser());
		return;
	}
	TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
	Client->GetUser([Weak](imtbl::passport::UserResult Result) {
		if (UImmutableAuthSubsystem* Self = Weak.Get())
		{
			Self->OnUserReady.Broadcast(Result.status.ok(), ToError(Result.status), Describe(Result.status), ToBlueprint(Result.user));
		}
	});
}

void UImmutableAuthSubsystem::GetTokens(TFunction<void(const FImmutableAuthTokens*, EImmutableAuthError, const FString&)> Done)
{
	if (!Client)
	{
		Done(nullptr, EImmutableAuthError::NotConfigured, kNotConfigured);
		return;
	}
	Client->GetUser([Done = MoveTemp(Done)](imtbl::passport::UserResult Result) {
		if (!Result.status.ok())
		{
			Done(nullptr, ToError(Result.status), Describe(Result.status));
			return;
		}
		FImmutableAuthTokens Tokens;
		Tokens.IdToken = FromStd(Result.user.id_token);
		Tokens.AccessToken = FromStd(Result.user.access_token);
		Done(&Tokens, EImmutableAuthError::None, FString());
	});
}

void UImmutableAuthSubsystem::Logout(bool bEndBrowserSession)
{
	if (!Client)
	{
		OnLogoutComplete.Broadcast(false, EImmutableAuthError::NotConfigured, kNotConfigured);
		return;
	}
	CancelLogin();
	const FString BrowserLogoutUrl = bEndBrowserSession ? FromStd(Client->LogoutUrl()) : FString();
	TWeakObjectPtr<UImmutableAuthSubsystem> Weak(this);
	Client->Logout([Weak](imtbl::passport::Status Status) {
		if (UImmutableAuthSubsystem* Self = Weak.Get())
		{
			Self->OnLogoutComplete.Broadcast(Status.ok(), ToError(Status), Describe(Status));
		}
	});
	OnSessionChanged.Broadcast();
	if (!BrowserLogoutUrl.IsEmpty())
	{
		const FString Return = LogoutRedirectUri.IsEmpty() ? RedirectUri : LogoutRedirectUri;
		// The page only has to be shown and dismissed; nothing is waiting for its redirect.
		const FString Error = ImmutableAuthPlatform::OpenLoginPage(BrowserLogoutUrl, Return, [](const FString&) {}, []() {});
		if (!Error.IsEmpty())
		{
			UE_LOG(LogImmutableAuth, Warning, TEXT("Could not open the browser logout page: %s"), *Error);
		}
	}
}
