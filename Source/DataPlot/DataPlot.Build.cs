using UnrealBuildTool;

public class DataPlot : ModuleRules
{
    public DataPlot(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "ApplicationCore", "EngineSettings", "HTTP" });
    }
}
