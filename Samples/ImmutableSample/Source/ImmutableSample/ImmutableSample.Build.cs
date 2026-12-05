using UnrealBuildTool;

public class ImmutableSample : ModuleRules
{
	public ImmutableSample(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ImmutableAudience", "ImmutableAuth", "ImmutableWallet" });
	}
}
