using UnrealBuildTool;

public class AudienceSampleEditorTarget : TargetRules
{
	public AudienceSampleEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AudienceSample");
	}
}
