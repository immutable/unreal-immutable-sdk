using UnrealBuildTool;

public class AudienceSample : ModuleRules
{
	public AudienceSample(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UMG", "ImmutableAudience" });
		// ApplicationCore: the Copy button's clipboard. Json: the traits and properties text boxes.
		PrivateDependencyModuleNames.AddRange(new[] { "ApplicationCore", "InputCore", "Json", "Slate", "SlateCore" });
	}
}
