#pragma once

// Unreal implementations of the core's ports. Everything here runs on the game thread.
#include "CoreMinimal.h"
#include "ImmutableAudienceCore/Ports.h"

namespace ImmutableAudience
{
inline std::string ToStd(const FString& S)
{
	const FTCHARToUTF8 Utf8(*S);
	return std::string(Utf8.Get(), Utf8.Length());
}

inline FString FromStd(const std::string& S)
{
	// The converter's buffer is not null-terminated when given a length, so pass the length to FString too.
	const FUTF8ToTCHAR Tchar(S.c_str(), static_cast<int32>(S.size()));
	return FString(Tchar.Length(), Tchar.Get());
}

class FUnrealClock final : public imtbl::audience::IClock
{
public:
	std::chrono::system_clock::time_point NowUtc() const override;
};

class FUnrealIdGenerator final : public imtbl::audience::IIdGenerator
{
public:
	std::string NewId() override;
};

/** Files live under Saved/, which is app-private on mobile. */
class FUnrealFileStore final : public imtbl::audience::IFileStore
{
public:
	/** SubDir isolates one instance (PIE client N) from the others: it becomes the root under Saved/. Empty = Saved/. */
	explicit FUnrealFileStore(const FString& SubDir = FString());
	bool ReadAll(const std::string& Path, std::string* Out) override;
	bool WriteAtomic(const std::string& Path, const std::string& Data) override;
	bool WriteInPlace(const std::string& Path, const std::string& Data) override;
	bool Remove(const std::string& Path) override;
	bool Exists(const std::string& Path) override;
	bool List(const std::string& Dir, std::vector<std::string>* Out) override;
	std::string Location() const override;

private:
	FString Resolve(const std::string& Path) const;
	FString Root;
};

class FUnrealHttpClient final : public imtbl::audience::IHttpClient
{
public:
	void Send(imtbl::audience::HttpRequest Request, std::function<void(imtbl::audience::HttpResponse)> Done) override;
};
} // namespace ImmutableAudience
