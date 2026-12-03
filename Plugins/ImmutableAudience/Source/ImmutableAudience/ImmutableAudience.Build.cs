using System.IO;
using UnrealBuildTool;

public class ImmutableAudience : ModuleRules
{
	public ImmutableAudience(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp17;
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutableAudienceCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Projects", "OnlineSubsystem" });  // OnlineSubsystem: Steam detection and ID only

		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// ATT status, IDFA and SKAdNetwork (AppleAttribution.mm). Only read when attribution is switched on.
			PublicFrameworks.AddRange(new[] { "AdSupport", "AppTrackingTransparency", "StoreKit" });
			PrivateDependencyModuleNames.Add("Launch");  // FIOSCoreDelegates::OnOpenURL (deep-link capture)
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "ImmutableAudience_UPL_Android.xml"));
		}
	}
}
