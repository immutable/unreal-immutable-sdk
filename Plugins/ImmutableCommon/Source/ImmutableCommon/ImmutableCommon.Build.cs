using System.IO;
using UnrealBuildTool;

// Code the Immutable plugins share. Engine-free (the CMake tests compile Private/Value.cpp directly); the module
// stub below is the only Unreal file.
public class ImmutableCommon : ModuleRules
{
	public ImmutableCommon(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		bEnableExceptions = false;  // the shared code is built with -fno-exceptions everywhere
		PublicDependencyModuleNames.Add("Core");
	}
}
