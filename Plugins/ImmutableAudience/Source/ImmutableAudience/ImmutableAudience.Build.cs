using UnrealBuildTool;

public class ImmutableAudience : ModuleRules
{
	public ImmutableAudience(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp17;
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutableAudienceCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects" });
	}
}
