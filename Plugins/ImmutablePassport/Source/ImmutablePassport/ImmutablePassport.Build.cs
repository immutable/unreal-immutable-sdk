using System.IO;
using UnrealBuildTool;

// Unreal glue for ImmutablePassportCore. Never compiled in CI yet.
public class ImmutablePassport : ModuleRules
{
	public ImmutablePassport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp17;
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutablePassportCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects" });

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
		}

		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// JNI helpers (FAndroidApplication) live in Launch. The UPL ships the Java side: Keystore store, Custom
			// Tab login and the redirect activity.
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutablePassport_UPL_Android.xml"));
		}
	}
}
