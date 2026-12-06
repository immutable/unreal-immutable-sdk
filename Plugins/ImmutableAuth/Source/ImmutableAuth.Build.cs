using System.IO;
using UnrealBuildTool;

// Sign-in: Unreal glue plus the engine-free core (Source/ImmutableAuthCore).
public class ImmutableAuth : ModuleRules
{
	public ImmutableAuth(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// No CppStandard: 5.8 rejects Cpp17, and every supported engine defaults to C++20. The core stays valid C++17
		// (CMake builds it that way), so this module only has to compile it under the engine's newer default.
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		bEnableExceptions = false;  // the core is built with -fno-exceptions everywhere

		// One module, two source trees. The engine-free core (Source/ImmutableAuthCore) is compiled into this module
		// instead of being its own module: a separate module becomes a separate shared library, and the core has
		// no export macros (it is built as a static library by CMake).
		PublicIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "ImmutableAuth", "Public"),
			Path.Combine(ModuleDirectory, "ImmutableAuthCore", "Public"),
		});
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutableAuth", "Private"));

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutableCommon" });  // ImmutableCommon: the shared JSON value
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "Sockets" });  // Sockets: the loopback sign-in listener (desktop)

		if (Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.IOS)
		{
			// Keychain (secure store), CommonCrypto (SHA-256) and ASWebAuthenticationSession (sign-in) are system frameworks.
			PublicFrameworks.AddRange(new[] { "Security", "Foundation", "AuthenticationServices" });
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.AddRange(new[] { "bcrypt.lib", "crypt32.lib", "advapi32.lib" });  // advapi32: the protocol handler registry keys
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
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutableAuth", "ImmutableAuth_UPL_Android.xml"));
		}
	}
}
