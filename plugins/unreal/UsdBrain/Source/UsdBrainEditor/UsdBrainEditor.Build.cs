using UnrealBuildTool;

/// Editor support: the .brainexec and .rigexec importers (with reimport),
/// asset definitions and the brain asset's details panel.
public class UsdBrainEditor : ModuleRules
{
    public UsdBrainEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "AssetDefinition",
            "AssetRegistry",
            "PropertyEditor",
            "Slate",
            "SlateCore",
            "UnrealEd",
            "UsdBrainRuntime",
        });
    }
}
