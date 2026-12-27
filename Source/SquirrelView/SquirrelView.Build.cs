using UnrealBuildTool;

public class SquirrelView : ModuleRules
{
    public SquirrelView(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore" });
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "RenderCore", "RHI", "Slate", "SlateCore", "ProceduralMeshComponent"
        });
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "Json", "AssetRegistry", "MeshDescription", "StaticMeshDescription", "UnrealEd" });
        }

        foreach (string Data in new[] { "Animal/Animal.bin", "Movement/Collision.bin",
            "Optics/camera.csv", "Optics/camera_open.csv", "Optics/camera_close.csv" })
        {
            RuntimeDependencies.Add("$(ProjectDir)/Experiments/SquirrelView/" + Data, StagedFileType.UFS);
        }
    }
}
