// In-engine checks of the Audience platform seams: file store and id generator. Run from Session Frontend >
// Automation, filter "Immutable.Audience". CI runs them on Linux (unreal-build.yml), Windows and Mac (unreal-desktop.yml).
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "UnrealPorts.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"

namespace
{
// Opens the file with no delete sharing, which blocks replacing or deleting it until it is closed. Null on failure.
void* LockFile(const FString& Path)
{
	HANDLE Handle = ::CreateFileW(*Path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	return Handle == INVALID_HANDLE_VALUE ? nullptr : Handle;
}

void UnlockFile(void* Handle)
{
	::CloseHandle(static_cast<HANDLE>(Handle));
}
} // namespace

#include "Windows/HideWindowsPlatformTypes.h"
#endif

using namespace ImmutableAudience;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceFileStoreTest, "Immutable.Audience.Ports.FileStoreRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FAudienceFileStoreTest::RunTest(const FString&)
{
	FUnrealFileStore Files;
	const std::string Dir = "imtbl_audience_test";
	const std::string Path = Dir + "/nested/file";
	std::string Out;
	TestTrue(TEXT("write creates parents"), Files.WriteAtomic(Path, "one"));
	TestTrue(TEXT("read"), Files.ReadAll(Path, &Out) && Out == "one");
	TestTrue(TEXT("atomic replace"), Files.WriteAtomic(Path, "two") && Files.ReadAll(Path, &Out) && Out == "two");
	TestTrue(TEXT("exists"), Files.Exists(Path));
	TestTrue(TEXT("list"), Files.List(Dir + "/nested").size() == 1);
	TestTrue(TEXT("remove"), Files.Remove(Path));
	TestFalse(TEXT("gone"), Files.Exists(Path));
	Files.Remove(Dir);
	return true;
}

#if PLATFORM_WINDOWS
// The replace fails for a real reason: the file is open elsewhere without delete sharing. The old value must survive.
// The old delete-then-move code would pass this too (the delete also fails on a locked file): it guards the failure
// path, not the crash gap, which this test does not reproduce.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceFileStoreLockedTest, "Immutable.Audience.Ports.FailedReplaceKeepsTheOldValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FAudienceFileStoreLockedTest::RunTest(const FString&)
{
	FUnrealFileStore Files;
	const std::string Dir = "imtbl_audience_test_locked";
	const std::string Path = Dir + "/file";
	std::string Out;
	if (!TestTrue(TEXT("write the old value"), Files.WriteAtomic(Path, "old")))
	{
		return false;
	}

	const FString Full = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()), FromStd(Path));
	void* Lock = LockFile(Full);
	if (!Lock)
	{
		AddError(TEXT("could not open the file to lock it, so the replace was not tested"));
		return false;
	}
	const bool bReplaced = Files.WriteAtomic(Path, "new");
	UnlockFile(Lock);

	TestFalse(TEXT("the replace reports failure while the file is locked"), bReplaced);
	TestTrue(TEXT("the old value survives"), Files.ReadAll(Path, &Out) && Out == "old");
	TestTrue(TEXT("the replace works again once the lock is gone"), Files.WriteAtomic(Path, "new") && Files.ReadAll(Path, &Out) && Out == "new");

	Files.Remove(Path);
	Files.Remove(Path + ".tmp");
	Files.Remove(Dir);
	return true;
}
#endif // PLATFORM_WINDOWS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceIdTest, "Immutable.Audience.Ports.IdIsLowercaseUuid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FAudienceIdTest::RunTest(const FString&)
{
	FUnrealIdGenerator Ids;
	const std::string A = Ids.NewId(), B = Ids.NewId();
	TestEqual(TEXT("36 characters"), static_cast<int32>(A.size()), 36);
	TestTrue(TEXT("hyphens in place"), A[8] == '-' && A[13] == '-' && A[18] == '-' && A[23] == '-');
	TestTrue(TEXT("lowercase"), A == std::string(TCHAR_TO_UTF8(*FString(UTF8_TO_TCHAR(A.c_str())).ToLower())));
	TestTrue(TEXT("unique"), A != B);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudienceStringConvTest, "Immutable.Audience.Ports.StringConversionIsExact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FAudienceStringConvTest::RunTest(const FString&)
{
	// FromStd once appended unterminated garbage to every string. Check the length, not just the prefix.
	for (const char* Text : {"a", "file", "imtbl_audience_test/nested/file", "https://api.immutable.com/v1/x?y=1", "h\xc3\xa9llo"})
	{
		const std::string In(Text);
		const FString Out = FromStd(In);
		TestEqual(TEXT("round trip"), ToStd(Out), In);
		TestEqual(TEXT("length"), Out.Len(), static_cast<int32>(FUTF8ToTCHAR(In.c_str()).Length()));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
