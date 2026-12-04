#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "ImmutableAuthCore/Url.h"
#include "LoopbackListener.h"
#include "UnrealPorts.h"

namespace ImmutableAuthPlatform
{
#if !PLATFORM_ANDROID && !PLATFORM_APPLE
namespace
{
TSharedPtr<FLoopbackListener> GListener;
} // namespace
#endif

void CloseLoginPage()
{
#if !PLATFORM_ANDROID && !PLATFORM_APPLE
	GListener.Reset();
#endif
}

#if !PLATFORM_ANDROID
void SetRedirectTarget(UImmutableAuthSubsystem*) {}
void ClearRedirectTarget(UImmutableAuthSubsystem*) {}
#endif

FString OpenLoginPage(const FString& Url, const FString& RedirectUri, TFunction<void(const FString&)> OnRedirect, TFunction<void()> OnAbandoned)
{
#if PLATFORM_ANDROID
	(void)RedirectUri;
	(void)OnRedirect;
	(void)OnAbandoned;
	return AndroidOpenLoginBrowser(ToStd(Url)) ? FString() : FString(TEXT("could not start the Custom Tab"));
#elif PLATFORM_APPLE
	const bool bStarted = AppleStartLoginSession(ToStd(Url), ToStd(RedirectUri),
		[OnRedirect = MoveTemp(OnRedirect), OnAbandoned = MoveTemp(OnAbandoned)](std::string Callback, bool /*bCancelled*/)
		{
			// Dismissed or failed gives no redirect: the login is abandoned. Hop off the main thread first.
			const FString Redirect = FromStd(Callback);
			AsyncTask(ENamedThreads::GameThread, [Redirect, OnRedirect, OnAbandoned]()
			{
				if (Redirect.IsEmpty())
				{
					OnAbandoned();
				}
				else
				{
					OnRedirect(Redirect);
				}
			});
		});
	return bStarted ? FString() : FString(TEXT("could not start the sign-in session (a custom scheme, or an https link on iOS 17.4 / macOS 14.4 and later)"));
#else
	CloseLoginPage();
	if (RedirectUri.StartsWith(TEXT("http://localhost")))
	{
		return TEXT("use http://127.0.0.1:<port>/... for the loopback redirect URI, not localhost");
	}
	int Port = 0;
	std::string Path;
	if (imtbl::passport::ParseLoopbackRedirect(ToStd(RedirectUri), &Port, &Path))
	{
		// Listen before opening the browser so the redirect can never arrive first. Same 10 minutes as the core's login timeout.
		GListener = MakeShared<FLoopbackListener>();
		const FString ListenError = GListener->Start(Port, FromStd(Path), 600.0, OnRedirect,
			[OnAbandoned]() { OnAbandoned(); });
		if (!ListenError.IsEmpty())
		{
			GListener.Reset();
			return ListenError;
		}
	}
	else
	{
		std::string Scheme;
		if (!imtbl::passport::ParseCustomSchemeRedirect(ToStd(RedirectUri), &Scheme))
		{
			return TEXT("on Windows and Linux the redirect URI must be http://127.0.0.1:<port>/... or a custom scheme such as mygame://callback");
		}
		// The OS delivers a custom-scheme redirect by starting the game; DesktopRedirect.cpp spools it to this process.
	}
	FString Error;
	FPlatformProcess::LaunchURL(*Url, nullptr, &Error);
	if (!Error.IsEmpty())
	{
		CloseLoginPage();
	}
	return Error;
#endif
}
} // namespace ImmutableAuthPlatform
