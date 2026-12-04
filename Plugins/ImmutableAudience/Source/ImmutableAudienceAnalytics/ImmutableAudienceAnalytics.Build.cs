using UnrealBuildTool;

// Optional adapter: lets code written against the engine's IAnalyticsProvider send to Immutable Audience.
public class ImmutableAudienceAnalytics : ModuleRules
{
	public ImmutableAudienceAnalytics(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Analytics", "ImmutableAudience" });
	}
}
