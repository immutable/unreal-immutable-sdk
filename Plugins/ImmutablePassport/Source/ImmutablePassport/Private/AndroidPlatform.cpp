#include "UnrealPorts.h"

#if PLATFORM_ANDROID

#include "Android/AndroidApplication.h"
#include "Android/AndroidJavaEnv.h"
#include "Android/AndroidJNI.h"
#include "Async/Async.h"
#include "ImmutablePassportSubsystem.h"

// Android glue for the native Passport: Keystore-backed secret storage, the Custom Tab login page, and the redirect
// coming back from PassportRedirectActivity. Written against the engine's JNI helpers; never compiled in an engine.

namespace ImmutablePassportPlatform
{
namespace
{
TWeakObjectPtr<UImmutablePassportSubsystem> GRedirectTarget;

struct FJni
{
	JNIEnv* Env = FAndroidApplication::GetJavaEnv();
	jclass Class = nullptr;

	explicit FJni(const char* ClassName) { Class = FAndroidApplication::FindJavaClass(ClassName); }
	bool Ok() const { return Env && Class && FJavaWrapper::GameActivityThis; }

	// A pending Java exception is cleared and reported as failure so it can never leak into the engine.
	bool Failed() const
	{
		if (!Env->ExceptionCheck())
		{
			return false;
		}
		Env->ExceptionClear();
		return true;
	}
};
} // namespace

void SetRedirectTarget(UImmutablePassportSubsystem* Target)
{
	GRedirectTarget = Target;
	// A redirect that reached the app before the game process was up (killed while the browser was open).
	FJni J("com/immutable/passport/PassportBrowser");
	jmethodID M = J.Ok() ? J.Env->GetStaticMethodID(J.Class, "takeStashedRedirect", "()Ljava/lang/String;") : nullptr;
	if (!M || J.Failed())
	{
		return;
	}
	jstring JUrl = static_cast<jstring>(J.Env->CallStaticObjectMethod(J.Class, M));
	if (J.Failed() || !JUrl)
	{
		return;
	}
	const FString Url = FJavaHelper::FStringFromLocalRef(J.Env, JUrl);
	AsyncTask(ENamedThreads::GameThread, [Weak = TWeakObjectPtr<UImmutablePassportSubsystem>(Target), Url]()
	{
		if (UImmutablePassportSubsystem* Self = Weak.Get())
		{
			Self->HandleRedirect(Url);
		}
	});
}

void ClearRedirectTarget(UImmutablePassportSubsystem* Target)
{
	// One PIE instance going away must not unhook another that registered later.
	if (GRedirectTarget.Get() == Target)
	{
		GRedirectTarget.Reset();
	}
}

bool AndroidKeystoreSet(const std::string& Key, const std::string& Value)
{
	FJni J("com/immutable/passport/PassportKeystore");
	if (!J.Ok())
	{
		return false;
	}
	jmethodID M = J.Env->GetStaticMethodID(J.Class, "set", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;)Z");
	auto JKey = FJavaHelper::ToJavaString(J.Env, FromStd(Key));
	auto JValue = FJavaHelper::ToJavaString(J.Env, FromStd(Value));
	if (!M || J.Failed())
	{
		return false;
	}
	const jboolean Ok = J.Env->CallStaticBooleanMethod(J.Class, M, FJavaWrapper::GameActivityThis, *JKey, *JValue);
	return !J.Failed() && Ok == JNI_TRUE;
}

bool AndroidKeystoreGet(const std::string& Key, std::string* Out)
{
	FJni J("com/immutable/passport/PassportKeystore");
	if (!J.Ok())
	{
		return false;
	}
	jmethodID M = J.Env->GetStaticMethodID(J.Class, "get", "(Landroid/app/Activity;Ljava/lang/String;)Ljava/lang/String;");
	auto JKey = FJavaHelper::ToJavaString(J.Env, FromStd(Key));
	if (!M || J.Failed())
	{
		return false;
	}
	auto Result = FJavaHelper::Wrap<jstring>(J.Env, static_cast<jstring>(J.Env->CallStaticObjectMethod(J.Class, M, FJavaWrapper::GameActivityThis, *JKey)));
	if (J.Failed() || !*Result)
	{
		return false;
	}
	*Out = ToStd(FJavaHelper::FStringFromLocalRef(J.Env, Result.Release()));
	return true;
}

bool AndroidKeystoreErase(const std::string& Key)
{
	FJni J("com/immutable/passport/PassportKeystore");
	if (!J.Ok())
	{
		return false;
	}
	jmethodID M = J.Env->GetStaticMethodID(J.Class, "erase", "(Landroid/app/Activity;Ljava/lang/String;)Z");
	auto JKey = FJavaHelper::ToJavaString(J.Env, FromStd(Key));
	if (!M || J.Failed())
	{
		return false;
	}
	const jboolean Ok = J.Env->CallStaticBooleanMethod(J.Class, M, FJavaWrapper::GameActivityThis, *JKey);
	return !J.Failed() && Ok == JNI_TRUE;
}

bool AndroidOpenLoginBrowser(const std::string& Url)
{
	FJni J("com/immutable/passport/PassportBrowser");
	if (!J.Ok())
	{
		return false;
	}
	jmethodID M = J.Env->GetStaticMethodID(J.Class, "open", "(Landroid/app/Activity;Ljava/lang/String;)Z");
	auto JUrl = FJavaHelper::ToJavaString(J.Env, FromStd(Url));
	if (!M || J.Failed())
	{
		return false;
	}
	const jboolean Ok = J.Env->CallStaticBooleanMethod(J.Class, M, FJavaWrapper::GameActivityThis, *JUrl);
	return !J.Failed() && Ok == JNI_TRUE;
}
} // namespace ImmutablePassportPlatform

// Android UI thread -> game thread. The subsystem decides whether the URL is its redirect.
JNI_METHOD void Java_com_epicgames_unreal_GameActivity_passportRedirect(JNIEnv* Env, jclass, jstring JUrl)
{
	if (!JUrl)
	{
		return;
	}
	const FString Url = FJavaHelper::FStringFromParam(Env, JUrl);
	AsyncTask(ENamedThreads::GameThread, [Url]()
	{
		if (UImmutablePassportSubsystem* Target = ImmutablePassportPlatform::GRedirectTarget.Get())
		{
			Target->HandleRedirect(Url);
		}
	});
}

// Android UI thread -> game thread: the player came back from the Custom Tab without a redirect.
JNI_METHOD void Java_com_epicgames_unreal_GameActivity_passportCancelled(JNIEnv*, jclass)
{
	AsyncTask(ENamedThreads::GameThread, []()
	{
		if (UImmutablePassportSubsystem* Target = ImmutablePassportPlatform::GRedirectTarget.Get())
		{
			Target->HandleLoginAbandoned();
		}
	});
}

#endif // PLATFORM_ANDROID
