using UnrealBuildTool;

public class ImmutableSampleTarget : TargetRules
{
	public ImmutableSampleTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("ImmutableSample");
	}
}
