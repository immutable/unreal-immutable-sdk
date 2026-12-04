// In-engine checks of the Audience platform seams: file store and id generator. Run from Session Frontend >
// Automation, filter "Immutable.Audience". Never run yet.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealPorts.h"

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
	{
		// Probe, to find out why the first read after the first write fails (temporary).
		const FString Full = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / FromStd(Path);
		FString ViaHelper;
		const bool bHelper = FFileHelper::LoadFileToString(ViaHelper, *Full);
		std::string ViaStore;
		const bool bStore = Files.ReadAll(Path, &ViaStore);
		const bool bExists = IFileManager::Get().FileExists(*Full);
		const int64 Size = IFileManager::Get().FileSize(*Full);
		FPlatformProcess::Sleep(0.3f);
		FString Later;
		const bool bLater = FFileHelper::LoadFileToString(Later, *Full);
		AddWarning(FString::Printf(TEXT("probe: path='%s' exists=%d size=%lld helper=%d('%s') store=%d later=%d('%s')"), *Full, bExists,
			Size, bHelper, *ViaHelper, bStore, bLater, *Later));
	}
	const bool bRead = Files.ReadAll(Path, &Out);
	TestTrue(*FString::Printf(TEXT("read (ok=%d, got '%hs')"), bRead, Out.c_str()), bRead && Out == "one");
	TestTrue(TEXT("atomic replace"), Files.WriteAtomic(Path, "two") && Files.ReadAll(Path, &Out) && Out == "two");
	{
		// Ask the engine directly what is on disk, in UTF-16 code units, so a mangled name is visible.
		TArray<FString> OnDisk;
		IFileManager::Get().FindFilesRecursive(OnDisk, *FPaths::Combine(FPaths::ProjectSavedDir(), FromStd(Dir)), TEXT("*"), true, false);
		for (const FString& Name : OnDisk)
		{
			FString Codes;
			for (const TCHAR C : Name)
			{
				Codes += FString::Printf(TEXT("%04x "), static_cast<uint32>(C));
			}
			AddWarning(FString::Printf(TEXT("on disk: '%s' = %s"), *Name, *Codes));
		}
	}
	TestTrue(TEXT("exists"), Files.Exists(Path));
	const std::vector<std::string> Listed = Files.List(Dir + "/nested");
	FString ListedNames;
	for (const std::string& Name : Listed)
	{
		ListedNames += TEXT("[");
		for (const unsigned char C : Name)
		{
			ListedNames += FString::Printf(TEXT("%02x"), C);
		}
		ListedNames += TEXT("]");
	}
	TestTrue(*FString::Printf(TEXT("list (got %d: %s)"), static_cast<int32>(Listed.size()), *ListedNames), Listed.size() == 1);
	TestTrue(TEXT("remove"), Files.Remove(Path));
	TestFalse(TEXT("gone"), Files.Exists(Path));
	if (!HasAnyErrors())
	{
		Files.Remove(Dir);  // kept on failure so CI can list what is on disk
	}
	return true;
}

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

#endif // WITH_DEV_AUTOMATION_TESTS
