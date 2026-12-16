using UnrealBuildTool;

/// StateTree tasks and conditions over UBrainComponent: an AI's StateTree
/// writes brain channels per state and reads Out channels and active brain
/// states. Needs the StateTree plugin (UE 5.4+).
public class UsdBrainStateTree : ModuleRules
{
    public UsdBrainStateTree(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "StateTreeModule",
            "UsdBrainRuntime",
        });
    }
}
