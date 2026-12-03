#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "UnrealPorts.h"

namespace ImmutablePassportPlatform
{
#if !PLATFORM_ANDROID
void SetRedirectTarget(UImmutablePassportSubsystem*) {}
#endif

FString OpenLoginPage(const FString& Url, const FString& RedirectUri, TFunction<void(const FString&)> OnRedirect, TFunction<void()> OnAbandoned)
{
#if PLATFORM_ANDROID
	(void)RedirectUri;
	(void)OnRedirect;
	(void)OnAbandoned;
	return AndroidOpenLoginBrowser(ToStd(Url)) ? FString() : FString(TEXT("could not start the Custom Tab"));
#elif PLATFORM_APPLE
	// The sheet needs the redirect's scheme (custom schemes only).
	int32 SchemeEnd = INDEX_NONE;
	RedirectUri.FindChar(TEXT(':'), SchemeEnd);
	const std::string Scheme = SchemeEnd > 0 ? ToStd(RedirectUri.Left(SchemeEnd)) : std::string();
	const bool bStarted = AppleStartLoginSession(ToStd(Url), Scheme,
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
	return bStarted ? FString() : FString(TEXT("could not start the sign-in session (the redirect URI needs a custom scheme)"));
#else
	(void)RedirectUri;
	(void)OnRedirect;
	(void)OnAbandoned;
	FString Error;
	FPlatformProcess::LaunchURL(*Url, nullptr, &Error);
	return Error;
#endif
}
} // namespace ImmutablePassportPlatform
