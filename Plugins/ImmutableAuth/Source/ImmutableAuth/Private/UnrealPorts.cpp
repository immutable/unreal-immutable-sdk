#include "UnrealPorts.h"

#include "ImmutableAuthPlatformHooks.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformFileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Char.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <dpapi.h>

namespace ImmutableAuthPlatform
{
namespace WinImpl
{
bool Random(std::uint8_t* Out, std::size_t Len)
{
	return BCryptGenRandom(nullptr, Out, static_cast<ULONG>(Len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

// Pseudo-handle, Windows 10 and later. A failure leaves zeros, which the server rejects as a
// PKCE mismatch rather than accepting a weak login.
void Sha256(const std::uint8_t* Data, std::size_t Len, std::uint8_t* Out)
{
	BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(Data), static_cast<ULONG>(Len), Out, 32);
}

// Current-user scope, no UI prompts.
bool Protect(const std::string& In, TArray<uint8>& Out)
{
	DATA_BLOB InBlob{static_cast<DWORD>(In.size()), reinterpret_cast<BYTE*>(const_cast<char*>(In.data()))};
	DATA_BLOB OutBlob{};
	if (!CryptProtectData(&InBlob, L"Immutable Passport", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &OutBlob))
	{
		return false;
	}
	Out.Append(OutBlob.pbData, OutBlob.cbData);
	LocalFree(OutBlob.pbData);
	return true;
}

bool Unprotect(const TArray<uint8>& In, std::string* Out)
{
	DATA_BLOB InBlob{static_cast<DWORD>(In.Num()), const_cast<BYTE*>(In.GetData())};
	DATA_BLOB OutBlob{};
	if (!CryptUnprotectData(&InBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &OutBlob))
	{
		return false;
	}
	Out->assign(reinterpret_cast<const char*>(OutBlob.pbData), OutBlob.cbData);
	LocalFree(OutBlob.pbData);
	return true;
}
} // namespace WinImpl
} // namespace ImmutableAuthPlatform
#include "Windows/HideWindowsPlatformTypes.h"
#elif !PLATFORM_APPLE
// OpenSSL's `typedef struct ui_st UI` collides with the engine's `namespace UI`; the engine's own code renames it like this.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/rand.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI
#endif

namespace ImmutableAuthPlatform
{
namespace
{
TSharedPtr<imtbl::passport::ISecureStore> GStoreOverride;
} // namespace

void RegisterSecureStore(TSharedPtr<imtbl::passport::ISecureStore> Store)
{
	GStoreOverride = MoveTemp(Store);
}

std::int64_t FUnrealClock::NowUnixSeconds() const
{
	return FDateTime::UtcNow().ToUnixTimestamp();
}

bool FUnrealRandom::Fill(std::uint8_t* Out, std::size_t Len)
{
#if PLATFORM_APPLE
	return AppleRandom(Out, Len);
#elif PLATFORM_WINDOWS
	return WinImpl::Random(Out, Len);
#else
	// Android, Linux and consoles: OpenSSL's CSPRNG (seeded from the OS; the engine ships it on these platforms).
	return RAND_bytes(Out, static_cast<int>(Len)) == 1;
#endif
}

std::array<std::uint8_t, 32> FUnrealHasher::Sha256(const std::uint8_t* Data, std::size_t Len)
{
	std::array<std::uint8_t, 32> Out{};
#if PLATFORM_APPLE
	AppleSha256(Data, Len, Out.data());
#elif PLATFORM_WINDOWS
	WinImpl::Sha256(Data, Len, Out.data());
#else
	SHA256(Data, Len, Out.data());
#endif
	return Out;
}

#if PLATFORM_WINDOWS
namespace
{
FString StorePath(const std::string& Key)
{
	// Keys contain '|', ':' and '/'; keep only characters that are safe in a file name.
	FString Safe;
	for (const TCHAR Ch : FromStd(Key))
	{
		Safe.AppendChar(FChar::IsAlnum(Ch) || Ch == TEXT('.') || Ch == TEXT('-') ? Ch : TEXT('_'));
	}
	return FPaths::ProjectSavedDir() / TEXT("ImmutableAuth") / (Safe + TEXT(".bin"));
}

} // namespace
#endif

bool FUnrealSecureStore::Get(const std::string& Key, std::string* Out)
{
	if (GStoreOverride.IsValid())
	{
		return GStoreOverride->Get(Key, Out);
	}
#if PLATFORM_APPLE
	return AppleKeychainGet(Key, Out);
#elif PLATFORM_WINDOWS
	TArray<uint8> Blob;
	return FFileHelper::LoadFileToArray(Blob, *StorePath(Key)) && WinImpl::Unprotect(Blob, Out);
#elif PLATFORM_ANDROID
	return AndroidKeystoreGet(Key, Out);
#elif PLATFORM_LINUX
	return LinuxSecretGet(Key, Out);
#else
	return false;
#endif
}

bool FUnrealSecureStore::Set(const std::string& Key, const std::string& Value)
{
	if (GStoreOverride.IsValid())
	{
		return GStoreOverride->Set(Key, Value);
	}
#if PLATFORM_APPLE
	return AppleKeychainSet(Key, Value);
#elif PLATFORM_WINDOWS
	TArray<uint8> Blob;
	if (!WinImpl::Protect(Value, Blob))
	{
		return false;
	}
	const FString Path = StorePath(Key);
	const FString Temp = Path + TEXT(".tmp");
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	Files.CreateDirectoryTree(*FPaths::GetPath(Path));
	// Write to a temp file, then replace the old one atomically: a crash leaves either the old token or the new one,
	// never neither. (A plain delete-then-move would lose the session if the process died between the two.)
	if (!FFileHelper::SaveArrayToFile(Blob, *Temp))
	{
		return false;
	}
	if (!::MoveFileExW(*Temp, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		Files.DeleteFile(*Temp);
		return false;
	}
	return true;
#elif PLATFORM_ANDROID
	return AndroidKeystoreSet(Key, Value);
#elif PLATFORM_LINUX
	return LinuxSecretSet(Key, Value);
#else
	return false;
#endif
}

bool FUnrealSecureStore::Erase(const std::string& Key)
{
	if (GStoreOverride.IsValid())
	{
		return GStoreOverride->Erase(Key);
	}
#if PLATFORM_APPLE
	return AppleKeychainErase(Key);
#elif PLATFORM_WINDOWS
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const FString Path = StorePath(Key);
	return !Files.FileExists(*Path) || Files.DeleteFile(*Path);
#elif PLATFORM_ANDROID
	return AndroidKeystoreErase(Key);
#elif PLATFORM_LINUX
	return LinuxSecretErase(Key);
#else
	return false;
#endif
}

void FUnrealScheduler::After(double Seconds, std::function<void()> Fn)
{
	// The core guards its own callbacks against outliving it, so this may fire after the owner is gone.
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([Fn = std::move(Fn)](float)
		{
			Fn();
			return false;  // one shot
		}),
		static_cast<float>(Seconds));
}

void FUnrealHttpClient::Send(imtbl::passport::HttpRequest Request, std::function<void(imtbl::passport::HttpResponse)> DoneIn)
{
	// Some UE HTTP backends fire the completion delegate with bConnected=false and then also
	// return false from ProcessRequest. The core requires exactly one callback.
	auto Fired = MakeShared<bool>(false);
	auto Done = [Fired, DoneIn = std::move(DoneIn)](imtbl::passport::HttpResponse Response)
	{
		if (*Fired)
		{
			return;
		}
		*Fired = true;
		DoneIn(std::move(Response));
	};
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(FromStd(Request.url));
	Http->SetVerb(FromStd(Request.method));
	for (const auto& Header : Request.headers)
	{
		Http->SetHeader(FromStd(Header.first), FromStd(Header.second));
	}
	Http->SetContentAsString(FromStd(Request.body));
	Http->SetTimeout(30.0f);
	Http->OnProcessRequestComplete().BindLambda(
		[Done](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			imtbl::passport::HttpResponse Out;
			if (!bConnected || !Response.IsValid())
			{
				Out.network_error = true;
				Out.error = "Request failed (offline, timeout or DNS)";
			}
			else
			{
				Out.status = Response->GetResponseCode();
				Out.body = ToStd(Response->GetContentAsString());
			}
			Done(std::move(Out));
		});
	if (!Http->ProcessRequest())
	{
		imtbl::passport::HttpResponse Out;
		Out.network_error = true;
		Out.error = "Could not start the request";
		Done(std::move(Out));
	}
}
} // namespace ImmutableAuthPlatform
