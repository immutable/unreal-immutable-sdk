using UnrealBuildTool;

// Engine-free core: standard C++ only. Must also build under CMake (Tests/core).
public class ImmutablePassportCore : ModuleRules
{
	public ImmutablePassportCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp17;
		bEnableExceptions = false;
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		PublicDependencyModuleNames.Add("Core");
		// Vendored XKCP (C, CC0): Keccak-256. See ThirdParty/xkcp/README.md.
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "ThirdParty", "xkcp"));
	}
}
