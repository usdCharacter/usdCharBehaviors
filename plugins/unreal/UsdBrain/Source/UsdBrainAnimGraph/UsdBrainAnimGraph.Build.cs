using UnrealBuildTool;

/// The Animation Blueprint node for FAnimNode_BrainPose. Uncooked-only: the
/// editor and uncooked runs load it, cooked games keep only the runtime node.
public class UsdBrainAnimGraph : ModuleRules
{
    public UsdBrainAnimGraph(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "AnimGraph",
            "BlueprintGraph",
            "UsdBrainRuntime",
        });
    }
}
