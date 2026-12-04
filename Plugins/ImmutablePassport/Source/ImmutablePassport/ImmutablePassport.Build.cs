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
			// Engines before 5.5 ship older Gradle and compile SDKs, which androidx.browser 1.8.0 does not support.
			// The two UPL files differ only in that dependency's version (checked in CI).
			bool bLegacyAndroid = Target.Version.MajorVersion == 5 && Target.Version.MinorVersion < 5;
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, bLegacyAndroid ? "ImmutablePassport_UPL_Android_Legacy.xml" : "ImmutablePassport_UPL_Android.xml"));
		}
	}
}
