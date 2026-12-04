// In-engine checks of the platform seams the engine-free core cannot test: the real hasher, RNG and secure
// store. Run from Session Frontend > Automation, filter "Immutable.Passport". Never run yet.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealPorts.h"

using namespace ImmutablePassportPlatform;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPassportSha256Test, "Immutable.Passport.Ports.Sha256KnownVector",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FPassportSha256Test::RunTest(const FString&)
{
	FUnrealHasher Hasher;
	const std::string In = "abc";
	const auto Out = Hasher.Sha256(reinterpret_cast<const std::uint8_t*>(In.data()), In.size());
	const std::uint8_t Expected[32] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
	                                   0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
	TestTrue(TEXT("SHA-256(\"abc\") matches FIPS 180-4"), FMemory::Memcmp(Out.data(), Expected, 32) == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPassportRandomTest, "Immutable.Passport.Ports.RandomFillsAndDiffers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FPassportRandomTest::RunTest(const FString&)
{
	FUnrealRandom Random;
	std::uint8_t A[32] = {}, B[32] = {};
	TestTrue(TEXT("first fill succeeds"), Random.Fill(A, sizeof(A)));
	TestTrue(TEXT("second fill succeeds"), Random.Fill(B, sizeof(B)));
	TestTrue(TEXT("two fills differ"), FMemory::Memcmp(A, B, sizeof(A)) != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPassportSecureStoreTest, "Immutable.Passport.Ports.SecureStoreRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FPassportSecureStoreTest::RunTest(const FString&)
{
	FUnrealSecureStore Store;
	const std::string Key = "automation-test|key";
	std::string Out;
#if PLATFORM_LINUX
	// Needs a running Secret Service (GNOME Keyring or similar). Without one the store fails closed, which is the
	// correct behaviour, so either outcome passes: what must never happen is a store that accepts and then loses it.
	if (Store.Set(Key, "secret-1"))
	{
		TestTrue(TEXT("get after set"), Store.Get(Key, &Out) && Out == "secret-1");
		TestTrue(TEXT("erase"), Store.Erase(Key));
		TestFalse(TEXT("gone after erase"), Store.Get(Key, &Out));
	}
	else
	{
		TestFalse(TEXT("get fails closed"), Store.Get(Key, &Out));
	}
#elif PLATFORM_APPLE || PLATFORM_WINDOWS || PLATFORM_ANDROID
	TestTrue(TEXT("set"), Store.Set(Key, "secret-1"));
	TestTrue(TEXT("get"), Store.Get(Key, &Out) && Out == "secret-1");
	TestTrue(TEXT("overwrite"), Store.Set(Key, "secret-2") && Store.Get(Key, &Out) && Out == "secret-2");
	TestTrue(TEXT("erase"), Store.Erase(Key));
	TestFalse(TEXT("gone after erase"), Store.Get(Key, &Out));
#else
	// Other platforms fail closed: nothing is ever stored.
	TestFalse(TEXT("set fails closed"), Store.Set(Key, "x"));
	TestFalse(TEXT("get fails closed"), Store.Get(Key, &Out));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPassportStringRoundTripTest, "Immutable.Passport.Ports.Utf8RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
bool FPassportStringRoundTripTest::RunTest(const FString&)
{
	const FString Text = TEXT("héllo 世界 \U0001F600");
	TestEqual(TEXT("UTF-8 round trip"), FromStd(ToStd(Text)), Text);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
