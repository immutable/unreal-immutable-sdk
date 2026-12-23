#include "AttributionProviders.h"

#include "CoreMinimal.h"

#if PLATFORM_ANDROID

#include <set>

#include "Android/AndroidApplication.h"
#include "Android/AndroidJavaEnv.h"
#include "Android/AndroidJNI.h"
#include "UnrealPorts.h"

// Android advertising ID and install referrer, through com.immutable.audience.AudienceAdIdFiles (see the UPL). That class
// is in every Android build. It is the only Java class this file names. The advertising ID is read in this launch and
// kept in memory by that class; only the install referrer is cached on disk.

namespace ImmutableAudience
{
namespace
{
using namespace imtbl::audience;

/** A Java exception must never reach the engine. */
bool Failed(JNIEnv* Env)
{
	if (!Env->ExceptionCheck())
	{
		return false;
	}
	Env->ExceptionClear();
	return true;
}

/** The Java class and the JNI handles to call it. Reachable is false when JNI or the class cannot be found. */
class FJavaFiles
{
public:
	FJavaFiles()
		: Env(FAndroidApplication::GetJavaEnv())
		, JavaClass(Env ? FAndroidApplication::FindJavaClass("com/immutable/audience/AudienceAdIdFiles") : nullptr)
	{
	}
	~FJavaFiles()
	{
		if (Env && JavaClass)
		{
			Env->DeleteLocalRef(JavaClass);
		}
	}
	FJavaFiles(const FJavaFiles&) = delete;
	FJavaFiles& operator=(const FJavaFiles&) = delete;

	bool Reachable() const { return Env && JavaClass; }

	void Refresh()
	{
		jobject Activity = FJavaWrapper::GameActivityThis;
		if (!Reachable() || !Activity)
		{
			return;
		}
		jmethodID M = Env->GetStaticMethodID(JavaClass, "refresh", "(Landroid/content/Context;)V");
		if (M && !Failed(Env))
		{
			Env->CallStaticVoidMethod(JavaClass, M, Activity);
			Failed(Env);
		}
	}

	/** The cached install referrer string. Empty when there is none. */
	std::string ReadReferrer()
	{
		jobject Activity = FJavaWrapper::GameActivityThis;
		if (!Reachable() || !Activity)
		{
			return std::string();
		}
		jmethodID M = Env->GetStaticMethodID(JavaClass, "readReferrer", "(Landroid/content/Context;)Ljava/lang/String;");
		if (!M || Failed(Env))
		{
			return std::string();
		}
		jstring Result = static_cast<jstring>(Env->CallStaticObjectMethod(JavaClass, M, Activity));
		if (Failed(Env) || !Result)
		{
			return std::string();
		}
		return ToStd(FJavaHelper::FStringFromLocalRef(Env, Result));
	}

	/** "pending" while this launch's read runs, "<id>\n<0|1>" when it answered, empty when it did not. */
	GaidRead ReadGaid()
	{
		if (!Reachable())
		{
			return GaidRead::Done();
		}
		jmethodID M = Env->GetStaticMethodID(JavaClass, "readGaid", "()Ljava/lang/String;");
		if (!M || Failed(Env))
		{
			return GaidRead::Done();
		}
		jstring Result = static_cast<jstring>(Env->CallStaticObjectMethod(JavaClass, M));
		if (Failed(Env) || !Result)
		{
			return GaidRead::Done();
		}
		const std::string Raw = ToStd(FJavaHelper::FStringFromLocalRef(Env, Result));
		if (Raw == "pending")
		{
			return GaidRead::Pending();
		}
		const size_t Nl = Raw.find('\n');
		if (Nl == std::string::npos)
		{
			return GaidRead::Done();
		}
		GaidInfo Info;
		Info.gaid = Raw.substr(0, Nl);
		Info.limit_ad_tracking = Raw.compare(Nl + 1, std::string::npos, "0") != 0;  // anything but "0" is treated as limited
		return GaidRead::Done(Info);
	}

	/** Deletes the named files. The names of those still there, or all of them when the call did not work. */
	std::set<std::string> DeleteNamed(const std::set<std::string>& Names)
	{
		jobject Activity = FJavaWrapper::GameActivityThis;
		jmethodID M = Reachable() ? Env->GetStaticMethodID(JavaClass, "deleteNamed", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;") : nullptr;
		if (!M || Failed(Env) || !Activity)
		{
			return Names;
		}
		std::string Joined;
		for (const std::string& N : Names)
		{
			Joined += N + "\n";
		}
		auto JNames = FJavaHelper::ToJavaString(Env, FromStd(Joined));
		jstring Result = static_cast<jstring>(Env->CallStaticObjectMethod(JavaClass, M, Activity, *JNames));
		if (Failed(Env) || !Result)
		{
			return Names;
		}
		const std::string Left = ToStd(FJavaHelper::FStringFromLocalRef(Env, Result));
		std::set<std::string> Survivors;
		std::size_t Start = 0;
		while (Start < Left.size())
		{
			const std::size_t End = Left.find('\n', Start);
			const std::string Name = Left.substr(Start, End == std::string::npos ? std::string::npos : End - Start);
			if (!Name.empty() && Names.count(Name) != 0)
			{
				Survivors.insert(Name);
			}
			Start = End == std::string::npos ? Left.size() : End + 1;
		}
		return Survivors;
	}

private:
	JNIEnv* Env;
	jclass JavaClass;
};

class FAndroidAttribution final : public IAttributionProvider
{
public:
	int AttStatus() override { return -1; }
	std::optional<std::string> Idfa() override { return std::nullopt; }
	bool RegisterSkan() override { return false; }

	GaidRead ReadGaid() override { return FJavaFiles().ReadGaid(); }

	std::optional<std::string> InstallReferrer() override
	{
		const std::string Raw = FJavaFiles().ReadReferrer();
		return Raw.empty() ? std::nullopt : std::optional<std::string>(Raw);
	}

	void Refresh() override { FJavaFiles().Refresh(); }
};

class FAndroidAdIdStore final : public IAdIdStore
{
public:
	void Delete(const std::set<std::string>& Names, std::set<std::string>* Survivors) override
	{
		FJavaFiles Files;
		if (!Files.Reachable())
		{
			// The Java is in every Android build, so this is a failure: count every file as still there.
			Survivors->insert(Names.begin(), Names.end());
			return;
		}
		const std::set<std::string> Left = Files.DeleteNamed(Names);
		Survivors->insert(Left.begin(), Left.end());
	}
};
} // namespace

std::unique_ptr<IAttributionProvider> MakePlatformAttribution() { return std::make_unique<FAndroidAttribution>(); }
std::unique_ptr<IAdIdStore> MakePlatformAdIdStore() { return std::make_unique<FAndroidAdIdStore>(); }
} // namespace ImmutableAudience

#endif // PLATFORM_ANDROID
