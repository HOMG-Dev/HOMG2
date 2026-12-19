using UnrealBuildTool;

public class SnowfordEditor : ModuleRules
{
    public SnowfordEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new [] {
            "Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry",
            "MeshDescription", "StaticMeshDescription", "PhysicsCore", "Json", "HOMG2"
        });
    }
}
