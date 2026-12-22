#include "UnrealPorts.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"

namespace
{
// Deleting the old file and then moving the new one in leaves a gap where a crash loses the old value, and the engine's
// MoveFile does not replace an existing file. This is one call. Like the engine's own file calls, it lifts the 260 limit.
bool MoveOverExisting(const FString& From, const FString& To)
{
	auto ToWin32 = [](FString Path)
	{
		FPaths::MakePlatformFilename(Path);
		if (Path.Len() >= 260 && !Path.StartsWith(TEXT("\\\\?\\")))
		{
			Path = Path.StartsWith(TEXT("\\\\")) ? TEXT("\\\\?\\UNC\\") + Path.RightChop(2) : TEXT("\\\\?\\") + Path;
		}
		return Path;
	};
	return ::MoveFileExW(*ToWin32(From), *ToWin32(To), MOVEFILE_REPLACE_EXISTING) != 0;
}
} // namespace

#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace ImmutableAudience
{
std::chrono::system_clock::time_point FUnrealClock::NowUtc() const
{
	// FDateTime ticks are 100 ns units since 0001-01-01; shift to the Unix epoch.
	const int64 Ticks = (FDateTime::UtcNow() - FDateTime::FromUnixTimestamp(0)).GetTicks();
	using Ticks100ns = std::chrono::duration<int64, std::ratio<1, 10000000>>;
	return std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(Ticks100ns(Ticks)));
}

std::string FUnrealIdGenerator::NewId()
{
	return ToStd(FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
}

FUnrealFileStore::FUnrealFileStore(const FString& SubDir) : Root(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()))
{
	if (!SubDir.IsEmpty())
	{
		Root = FPaths::Combine(Root, SubDir);
	}
}

FString FUnrealFileStore::Resolve(const std::string& Path) const
{
	return FPaths::Combine(Root, FromStd(Path));
}

bool FUnrealFileStore::ReadAll(const std::string& Path, std::string* Out)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Resolve(Path)))
	{
		return false;
	}
	*Out = ToStd(Text);
	return true;
}

bool FUnrealFileStore::WriteAtomic(const std::string& Path, const std::string& Data)
{
	const FString Final = Resolve(Path);
	const FString Tmp = Final + TEXT(".tmp");
	// IPlatformFile::MoveFile is rename(2) where the platform allows it. IFileManager::Move can be a copy and a delete,
	// which is not atomic.
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	Files.CreateDirectoryTree(*FPaths::GetPath(Final));
	if (!FFileHelper::SaveStringToFile(FromStd(Data), *Tmp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
#if PLATFORM_WINDOWS
	return MoveOverExisting(Tmp, Final);
#else
	return Files.MoveFile(*Final, *Tmp);
#endif
}

bool FUnrealFileStore::WriteInPlace(const std::string& Path, const std::string& Data)
{
	const FString Full = Resolve(Path);
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.FileExists(*Full))
	{
		return false;
	}
	// Append mode opens without truncating, so a write that finds no free space leaves the old bytes in place.
	TUniquePtr<IFileHandle> Handle(Files.OpenWrite(*Full, /*bAppend*/ true, /*bAllowRead*/ true));
	if (!Handle || !Handle->Seek(0))
	{
		return false;
	}
	const int64 Size = static_cast<int64>(Data.size());
	if (!Handle->Write(reinterpret_cast<const uint8*>(Data.data()), Size))
	{
		return false;
	}
	return Handle->Size() <= Size || Handle->Truncate(Size);
}

bool FUnrealFileStore::Remove(const std::string& Path)
{
	return IFileManager::Get().Delete(*Resolve(Path), /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
}

bool FUnrealFileStore::Exists(const std::string& Path)
{
	const FString Full = Resolve(Path);
	return IFileManager::Get().FileExists(*Full) || IFileManager::Get().DirectoryExists(*Full);
}

bool FUnrealFileStore::List(const std::string& Dir, std::vector<std::string>* Out)
{
	Out->clear();
	const FString Full = Resolve(Dir);
	// A folder that is not there holds nothing. One that is there and cannot be opened is a failure, not an empty list:
	// an erase must not take it for a folder with nothing left to delete.
	if (!IFileManager::Get().DirectoryExists(*Full))
	{
		return true;
	}
	return IFileManager::Get().IterateDirectory(*Full,
		[Out](const TCHAR* Entry, bool bIsDirectory)
		{
			if (!bIsDirectory)
			{
				Out->push_back(ToStd(FPaths::GetCleanFilename(FString(Entry))));
			}
			return true;
		});
}

std::string FUnrealFileStore::Location() const
{
	return ToStd(Root);
}

void FUnrealHttpClient::Send(imtbl::audience::HttpRequest Request, std::function<void(imtbl::audience::HttpResponse)> Done)
{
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
			imtbl::audience::HttpResponse Out;
			if (!bConnected || !Response.IsValid())
			{
				Out.network_error = true;
				Out.error = "Request failed (offline, timeout or DNS)";
			}
			else
			{
				Out.status = Response->GetResponseCode();
				Out.body = ToStd(Response->GetContentAsString());
				Out.retry_after = ToStd(Response->GetHeader(TEXT("Retry-After")));
			}
			Done(std::move(Out));
		});
	if (!Http->ProcessRequest())
	{
		imtbl::audience::HttpResponse Out;
		Out.network_error = true;
		Out.error = "Could not start the request";
		Done(std::move(Out));
	}
}
} // namespace ImmutableAudience
