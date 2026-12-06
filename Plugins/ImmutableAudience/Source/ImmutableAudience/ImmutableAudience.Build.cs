using EpicGames.Core;
using System.IO;
using UnrealBuildTool;

public class ImmutableAudience : ModuleRules
{
	public ImmutableAudience(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// No CppStandard: 5.8 rejects Cpp17, and every supported engine defaults to C++20. The core stays valid C++17
		// (CMake builds it that way), so this module only has to compile it under the engine's newer default.
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		bEnableExceptions = false;  // the core is built with -fno-exceptions everywhere

		// The module lives in its own folder (Source/ImmutableAudience), not at Source/: UnrealBuildTool does not look
		// for further modules below a folder that holds a Build.cs, and the analytics adapter is a second module.
		// One module, two source trees. The engine-free core (Source/ImmutableAudience/ImmutableAudienceCore) is compiled into this module
		// instead of being its own module: a separate module becomes a separate shared library, and the core has
		// no export macros (it is built as a static library by CMake).
		PublicIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "Public"),
			Path.Combine(ModuleDirectory, "ImmutableAudienceCore", "Public"),
		});
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutableCommon" });  // ImmutableCommon: the shared JSON value
		// OnlineSubsystem: Steam detection and ID only. It stays a hard dependency: see "Dependencies" in the README.
		// ApplicationCore: screen size and DPI for the device context (DeviceInfo.cpp).
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "OnlineSubsystem", "EngineSettings", "ApplicationCore" });

		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// ATT status, IDFA and SKAdNetwork (AppleAttribution.mm). Only read when attribution is switched on.
			PublicFrameworks.AddRange(new[] { "AdSupport", "AppTrackingTransparency", "StoreKit" });
			PrivateDependencyModuleNames.Add("Launch");  // FIOSCoreDelegates::OnOpenURL (deep-link capture)

			// Privacy manifest. Two variants, as in the Unity SDK: the attribution one (IDFA, tracking domain) when the
			// project turns Enable Mobile Attribution on, the base one otherwise. Both files are named
			// PrivacyInfo.xcprivacy, so each sits in its own folder. NOT VERIFIED on a real iOS build: see "iOS privacy
			// manifest" in the README for how to check that the file lands in the .app, and the fallback.
			bool bAttribution = false;
			if (Target.ProjectFile != null)
			{
				ConfigHierarchy GameConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, DirectoryReference.FromFile(Target.ProjectFile), Target.Platform);
				GameConfig.GetBool("/Script/ImmutableAudience.ImmutableAudienceSettings", "bEnableMobileAttribution", out bAttribution);
			}
			string Manifest = Path.Combine(PluginDirectory, "Resources", "PrivacyManifest", bAttribution ? "Attribution" : "Base", "PrivacyInfo.xcprivacy");
			// The empty subfolder puts the file at the root of the .app, where iOS looks for it.
			AdditionalBundleResources.Add(new ModuleRules.BundleResource(Manifest, ""));
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutableAudience_UPL_Android.xml"));
		}
	}
}
