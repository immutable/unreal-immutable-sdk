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

		// One module, two source trees. The engine-free core (Source/ImmutableAudienceCore) is compiled into this module
		// instead of being its own module: a separate module becomes a separate shared library, and the core has
		// no export macros (it is built as a static library by CMake).
		PublicIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "ImmutableAudience", "Public"),
			Path.Combine(ModuleDirectory, "ImmutableAudienceCore", "Public"),
		});
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutableAudience", "Private"));

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings" });
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "OnlineSubsystem", "EngineSettings" });  // OnlineSubsystem: Steam detection and ID only

		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// ATT status, IDFA and SKAdNetwork (AppleAttribution.mm). Only read when attribution is switched on.
			PublicFrameworks.AddRange(new[] { "AdSupport", "AppTrackingTransparency", "StoreKit" });
			PrivateDependencyModuleNames.Add("Launch");  // FIOSCoreDelegates::OnOpenURL (deep-link capture)
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutableAudience", "ImmutableAudience_UPL_Android.xml"));
		}
	}
}
