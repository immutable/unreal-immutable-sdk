#include "DesktopRedirect.h"

#if !PLATFORM_ANDROID && !PLATFORM_APPLE
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ImmutableAuthCore/Url.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealPorts.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace ImmutableAuthPlatform
{
namespace
{
constexpr int64 kMaxRedirectBytes = 4096;
constexpr double kMaxAgeSeconds = 600.0;  // the core's login timeout
constexpr double kAliveSeconds = 5.0;     // a running game refreshes its heartbeat twice a second

FString SpoolDir() { return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ImmutableAuth"), TEXT("redirect"))); }
FString HeartbeatFile() { return FPaths::Combine(SpoolDir(), TEXT("alive")); }

double NowSeconds() { return FDateTime::UtcNow().ToUnixTimestamp(); }

bool PeerAlive()
{
	FString Text;
	return FFileHelper::LoadFileToString(Text, *HeartbeatFile()) && FMath::Abs(NowSeconds() - FCString::Atod(*Text)) <= kAliveSeconds;  // a future-dated file is not alive either
}

FTSTicker::FDelegateHandle GTick;
TFunction<void(const FString&)> GOnRedirect;
bool GSpooled = false;

bool Poll(float)
{
	// ponytail: a heartbeat file instead of a lock or socket. A crashed game looks alive for 5 s; the player retries.
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("%.0f"), NowSeconds()), *HeartbeatFile());
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(SpoolDir(), TEXT("*.url")), true, false);
	for (const FString& Name : Files)
	{
		const FString Path = FPaths::Combine(SpoolDir(), Name);
		const FDateTime Written = IFileManager::Get().GetTimeStamp(*Path);
		const int64 Size = IFileManager::Get().FileSize(*Path);
		FString Url;
		const bool bRead = Size > 0 && Size <= kMaxRedirectBytes && FFileHelper::LoadFileToString(Url, *Path);
		IFileManager::Get().Delete(*Path, false, true, true);  // consumed, or junk: either way it goes
		if (bRead && (FDateTime::UtcNow() - Written).GetTotalSeconds() <= kMaxAgeSeconds && GOnRedirect)
		{
			GOnRedirect(Url);
		}
	}
	return true;
}
} // namespace

bool SpoolLaunchRedirect(const FString& RedirectUri)
{
	if (GSpooled || RedirectUri.IsEmpty())
	{
		return false;
	}
	std::vector<std::string> Parsed;
	const TCHAR* Ptr = FCommandLine::GetOriginal();  // the line as launched, with the quoted URL intact
	FString Token;
	while (FParse::Token(Ptr, Token, false))
	{
		Parsed.push_back(ToStd(Token));
	}
	const std::string Url = imtbl::passport::FindRedirectInArgs(Parsed, ToStd(RedirectUri));
	if (Url.empty())
	{
		return false;
	}
	GSpooled = true;
	const bool bAlive = PeerAlive();
	const FString Tmp = FPaths::Combine(SpoolDir(), FGuid::NewGuid().ToString() + TEXT(".tmp"));
	bool bSpooled = false;
	if (FFileHelper::SaveStringToFile(FromStd(Url), *Tmp))
	{
		bSpooled = IFileManager::Get().Move(*FPaths::ChangeExtension(Tmp, TEXT("url")), *Tmp);  // atomic: the poller never sees half a URL
	}
	return bAlive && bSpooled;  // only exit when the running game will actually receive the URL
}

void StartRedirectSpool(TFunction<void(const FString&)> OnRedirect)
{
	StopRedirectSpool();
	GOnRedirect = MoveTemp(OnRedirect);
	IFileManager::Get().MakeDirectory(*SpoolDir(), true);
	GTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Poll), 0.5f);
}

void StopRedirectSpool()
{
	if (GTick.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GTick);
		GTick.Reset();
	}
	GOnRedirect = nullptr;
}

FString RegisterProtocolHandler(const FString& Scheme)
{
#if WITH_EDITOR
	return TEXT("not in the editor: it would register UnrealEditor");
#elif PLATFORM_WINDOWS
	const FString Exe = FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath()).Replace(TEXT("/"), TEXT("\\"));
	const FString Root = TEXT("Software\\Classes\\") + Scheme;
	const FString Command = FString::Printf(TEXT("\"%s\" \"%%1\""), *Exe);
	auto Set = [](const FString& Key, const TCHAR* Name, const FString& Value) {
		return RegSetKeyValueW(HKEY_CURRENT_USER, *Key, Name, REG_SZ, *Value, (Value.Len() + 1) * sizeof(TCHAR)) == ERROR_SUCCESS;
	};
	if (!Set(Root, nullptr, TEXT("URL:") + Scheme) || !Set(Root, TEXT("URL Protocol"), FString()) ||
		!Set(Root + TEXT("\\shell\\open\\command"), nullptr, Command))
	{
		return TEXT("could not write HKCU\\Software\\Classes");
	}
	return FString();
#elif PLATFORM_LINUX
	// Desktop Entry spec: quote the Exec program, and %u is one URL argument.
	const FString Exe = FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath()).Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\""));
	const FString Dir = FPaths::Combine(FPlatformProcess::UserHomeDir(), TEXT(".local/share/applications"));
	const FString Name = FString::Printf(TEXT("immutable-auth-%s.desktop"), *Scheme);
	const FString Entry = FString::Printf(
		TEXT("[Desktop Entry]\nType=Application\nName=%s\nExec=\"%s\" %%u\nNoDisplay=true\nMimeType=x-scheme-handler/%s;\n"),
		FApp::GetProjectName(), *Exe, *Scheme);
	IFileManager::Get().MakeDirectory(*Dir, true);
	if (!FFileHelper::SaveStringToFile(Entry, *FPaths::Combine(Dir, Name)))
	{
		return TEXT("could not write the .desktop file");
	}
	int32 Code = 0;
	FString Out, Err;
	FPlatformProcess::ExecProcess(TEXT("xdg-mime"), *FString::Printf(TEXT("default %s x-scheme-handler/%s"), *Name, *Scheme), &Code, &Out, &Err);
	return Code == 0 ? FString() : TEXT("xdg-mime failed (is xdg-utils installed?)");
#else
	return TEXT("not supported on this platform");
#endif
}
} // namespace ImmutableAuthPlatform
#endif
