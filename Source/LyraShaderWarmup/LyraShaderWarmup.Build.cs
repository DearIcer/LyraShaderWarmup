using UnrealBuildTool;

public class LyraShaderWarmup : ModuleRules
{
	public LyraShaderWarmup(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "CommonGame", "RenderCore", "RHI", "Slate", "SlateCore" });
	}
}
