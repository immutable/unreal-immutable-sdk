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

		// The engine-free core (ImmutableAudienceCore) is compiled into this module, not built as a module of its own: it has
		// no export macros (CMake builds it as a static library). Its headers stay private, since nothing in it is exported.
		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public"));
		PrivateIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "Private"),
			Path.Combine(ModuleDirectory, "ImmutableAudienceCore", "Public"),
		});

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings" });
		// OnlineSubsystem: Steam detection and ID only (a hard dependency, see "Known limits" in the README).
		// ApplicationCore: screen size and DPI (DeviceInfo.cpp). UMG: button click capture. Slate, SlateCore and InputCore:
		// the in-engine button click tests. All four are runtime modules.
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "OnlineSubsystem", "EngineSettings", "ApplicationCore", "Slate", "SlateCore", "InputCore", "UMG" });

		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// Launch: the JNI header for the advertising ID and install referrer (AndroidAttribution.cpp). The UPL adds the Java it calls.
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutableAudience_UPL_Android.xml"));
		}
	}
}
