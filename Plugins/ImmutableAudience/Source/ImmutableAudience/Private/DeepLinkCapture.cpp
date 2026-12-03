#include "DeepLinkCapture.h"

#include <string>
#include <vector>

#include "Async/Async.h"
#include "ImmutableAudienceCore/DeepLink.h"
#include "Misc/CommandLine.h"
#include "UnrealPorts.h"

#if PLATFORM_ANDROID
#include "Android/AndroidJNI.h"
#endif

namespace ImmutableAudience
{
namespace
{
TFunction<void(const FString&)> GOnUrl;

void Deliver(const FString& Url)
{
	AsyncTask(ENamedThreads::GameThread, [Url]()
	{
		if (GOnUrl)
		{
			GOnUrl(Url);
		}
	});
}
} // namespace

#if PLATFORM_IOS
// Defined in AppleDeepLink.mm (needs Objective-C types).
void BindIosOpenUrl(TFunction<void(const FString&)> OnUrl);
void UnbindIosOpenUrl();
#endif

void StartDeepLinkCapture(TFunction<void(const FString&)> OnUrl)
{
	GOnUrl = MoveTemp(OnUrl);

#if !PLATFORM_ANDROID && !PLATFORM_IOS
	// A protocol handler starts the game with the URL as an argument. Warm links on desktop are not captured.
	TArray<FString> Parts;
	FString(FCommandLine::Get()).ParseIntoArray(Parts, TEXT(" "), true);
	for (const FString& Part : Parts)
	{
		if (Part.Contains(TEXT("://")))
		{
			Deliver(Part.TrimQuotes());
		}
	}
	// A launcher or shortcut may pass campaign data as -utm_source=x. Only allow-listed arguments are read.
	std::vector<std::string> Args;
	for (const FString& Part : Parts)
	{
		Args.push_back(TCHAR_TO_UTF8(*Part.TrimQuotes()));
	}
	const std::string LaunchUrl = imtbl::audience::LaunchArgsAsUrl(Args);
	if (!LaunchUrl.empty())
	{
		Deliver(UTF8_TO_TCHAR(LaunchUrl.c_str()));
	}
#endif
#if PLATFORM_IOS
	BindIosOpenUrl([](const FString& Url) { Deliver(Url); });
#endif
}

void StopDeepLinkCapture()
{
	GOnUrl = nullptr;
#if PLATFORM_IOS
	UnbindIosOpenUrl();
#endif
}
} // namespace ImmutableAudience

#if PLATFORM_ANDROID
// Android UI thread -> game thread. Injected into GameActivity by ImmutableAudience_UPL_Android.xml.
JNI_METHOD void Java_com_epicgames_unreal_GameActivity_audienceDeepLink(JNIEnv* Env, jclass, jstring JUrl)
{
	if (JUrl)
	{
		ImmutableAudience::Deliver(FJavaHelper::FStringFromParam(Env, JUrl));
	}
}
#endif
