using UnrealBuildTool;

public class ImmutableSampleEditorTarget : TargetRules
{
	public ImmutableSampleEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("ImmutableSample");
	}
}
