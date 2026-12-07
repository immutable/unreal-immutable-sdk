#include "AttributionProviders.h"

#include "CoreMinimal.h"

#if PLATFORM_ANDROID

#include "Android/AndroidApplication.h"
#include "Android/AndroidJavaEnv.h"
#include "Android/AndroidJNI.h"
#include "UnrealPorts.h"

// Android advertising ID and install referrer, through com.immutable.audience.AudienceAttribution (see the UPL).
// Written against the engine's JNI helpers; never compiled in an engine.

namespace ImmutableAudience
{
namespace
{
using namespace imtbl::audience;

class FAndroidAttribution final : public IAttributionProvider
{
public:
	int AttStatus() override { return -1; }
	std::optional<std::string> Idfa() override { return std::nullopt; }
	bool RegisterSkan() override { return false; }

	std::optional<GaidInfo> CachedGaid() override
	{
		const std::string Raw = ReadCached("gaid");
		const size_t Nl = Raw.find('\n');
		if (Raw.empty() || Nl == std::string::npos)
		{
			return std::nullopt;
		}
		GaidInfo Info;
		Info.gaid = Raw.substr(0, Nl);
		Info.limit_ad_tracking = Raw.compare(Nl + 1, std::string::npos, "0") != 0;  // anything but "0" is treated as limited
		return Info;
	}

	std::optional<std::string> InstallReferrer() override
	{
		const std::string Raw = ReadCached("install_referrer");
		return Raw.empty() ? std::nullopt : std::optional<std::string>(Raw);
	}

	void Refresh() override { CallVoid("refresh"); }
	void ClearAdIds() override { CallVoid("clear"); }

private:
	static bool Failed(JNIEnv* Env)
	{
		if (!Env->ExceptionCheck())
		{
			return false;
		}
		Env->ExceptionClear();  // never let a Java exception reach the engine
		return true;
	}

	static void CallVoid(const char* Method)
	{
		JNIEnv* Env = FAndroidApplication::GetJavaEnv();
		jclass Class = FAndroidApplication::FindJavaClass("com/immutable/audience/AudienceAttribution");
		if (!Env || !Class || !FJavaWrapper::GameActivityThis)
		{
			return;
		}
		jmethodID M = Env->GetStaticMethodID(Class, Method, "(Landroid/content/Context;)V");
		if (M && !Failed(Env))
		{
			Env->CallStaticVoidMethod(Class, M, FJavaWrapper::GameActivityThis);
			Failed(Env);
		}
	}

	static std::string ReadCached(const char* Name)
	{
		JNIEnv* Env = FAndroidApplication::GetJavaEnv();
		jclass Class = FAndroidApplication::FindJavaClass("com/immutable/audience/AudienceAttribution");
		if (!Env || !Class || !FJavaWrapper::GameActivityThis)
		{
			return std::string();
		}
		jmethodID M = Env->GetStaticMethodID(Class, "readCached", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;");
		if (!M || Failed(Env))
		{
			return std::string();
		}
		auto JName = FJavaHelper::ToJavaString(Env, FString(UTF8_TO_TCHAR(Name)));
		jstring Result = static_cast<jstring>(Env->CallStaticObjectMethod(Class, M, FJavaWrapper::GameActivityThis, *JName));
		if (Failed(Env) || !Result)
		{
			return std::string();
		}
		return ToStd(FJavaHelper::FStringFromLocalRef(Env, Result));
	}
};
} // namespace

std::unique_ptr<IAttributionProvider> MakePlatformAttribution() { return std::make_unique<FAndroidAttribution>(); }
bool RequestTrackingPrompt(std::function<void(int)>) { return false; }
} // namespace ImmutableAudience

#endif // PLATFORM_ANDROID
