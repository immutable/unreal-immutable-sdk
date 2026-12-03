using UnrealBuildTool;

// Engine-free core: standard C++ only. Must also build under CMake (Tests/core).
public class ImmutableAudienceCore : ModuleRules
{
	public ImmutableAudienceCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp17;
		bEnableExceptions = false;
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		PublicDependencyModuleNames.Add("Core");
	}
}
