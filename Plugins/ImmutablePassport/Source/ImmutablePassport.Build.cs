using System.IO;
using UnrealBuildTool;

// Unreal glue plus the engine-free core (Source/ImmutablePassportCore).
public class ImmutablePassport : ModuleRules
{
	public ImmutablePassport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// No CppStandard: 5.8 rejects Cpp17, and every supported engine defaults to C++20. The core stays valid C++17
		// (CMake builds it that way), so this module only has to compile it under the engine's newer default.
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		bEnableExceptions = false;  // the core is built with -fno-exceptions everywhere

		// One module, two source trees. The engine-free core (Source/ImmutablePassportCore) is compiled into this module
		// instead of being its own module: a separate module becomes a separate shared library, and the core has
		// no export macros (it is built as a static library by CMake).
		PublicIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "ImmutablePassport", "Public"),
			Path.Combine(ModuleDirectory, "ImmutablePassportCore", "Public"),
		});
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutablePassport", "Private"));

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings" });
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "Sockets" });  // Sockets: the loopback sign-in listener (desktop)
		// Vendored XKCP (C, CC0): Keccak-256. See ThirdParty/xkcp/README.md.
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutablePassportCore", "ThirdParty", "xkcp"));

		if (Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.IOS)
		{
			// Keychain (secure store), CommonCrypto (SHA-256) and ASWebAuthenticationSession (sign-in) are system frameworks.
			PublicFrameworks.AddRange(new[] { "Security", "Foundation", "AuthenticationServices" });
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.AddRange(new[] { "bcrypt.lib", "crypt32.lib" });
		}
		else if (Target.Platform == UnrealTargetPlatform.Android || Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			// SHA-256 comes from the engine's bundled OpenSSL on these platforms.
			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
			if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
			{
				PublicSystemLibraries.Add("dl");  // libsecret is loaded with dlopen (Private/Linux/LinuxSecretStore.cpp)
			}
		}

		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// JNI helpers (FAndroidApplication) live in Launch. The UPL ships the Java side: Keystore store, Custom
			// Tab login and the redirect activity.
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutablePassport", "ImmutablePassport_UPL_Android.xml"));
		}
	}
}
