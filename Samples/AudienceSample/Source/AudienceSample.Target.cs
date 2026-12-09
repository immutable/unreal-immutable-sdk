using UnrealBuildTool;

public class AudienceSampleTarget : TargetRules
{
	public AudienceSampleTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AudienceSample");
	}
}
