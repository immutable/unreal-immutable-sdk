using System.IO;
using UnrealBuildTool;

// zkEVM wallet: Unreal glue plus the engine-free core (Source/ImmutableWalletCore). Signs in through the ImmutableAuth plugin.
public class ImmutableWallet : ModuleRules
{
	public ImmutableWallet(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// No CppStandard: 5.8 rejects Cpp17, and every supported engine defaults to C++20. The core stays valid C++17.
		bUseUnity = false;  // anonymous-namespace helpers repeat across files
		bEnableExceptions = false;  // the core is built with -fno-exceptions everywhere

		// The core is compiled into this module rather than being a module of its own (it has no export macros).
		PublicIncludePaths.AddRange(new[]
		{
			Path.Combine(ModuleDirectory, "ImmutableWallet", "Public"),
			Path.Combine(ModuleDirectory, "ImmutableWalletCore", "Public"),
		});
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutableWallet", "Private"));

		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "ImmutableAuth", "ImmutableCommon" });  // Wallet uses the shared JSON value directly
		// Vendored XKCP (C, CC0): Keccak-256. See ImmutableWalletCore/ThirdParty/xkcp/README.md.
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ImmutableWalletCore", "ThirdParty", "xkcp"));
	}
}
