using UnrealBuildTool;

public class HOMG2Volumes : ModuleRules
{
    public HOMG2Volumes(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.Add("Core");
        PrivateDependencyModuleNames.AddRange(new string[] { "CoreUObject", "Engine", "RHI", "RenderCore", "Renderer" });
    }
}
