using UnrealBuildTool;

/// The runtime half of usdBrain: the brain and rig assets, UBrainComponent
/// (channel adapter, tick driver, root motion, event and world query
/// bridges, rollback), the FAnimNode_BrainPose pose bridge, and the
/// engine-independent core under Private/Core.
public class UsdBrainRuntime : ModuleRules
{
    public UsdBrainRuntime(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        // Private/Core is plain C++17 with no engine include (it is also
        // built and tested outside the engine). Kept out of unity blobs so
        // each core file compiles exactly as it does there.
        bUseUnity = false;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "EnhancedInput",
            "GameplayTags",
            "UsdBrainNative",
        });

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "AIModule",
            "GameplayAbilities",
            "NavigationSystem",
            "Projects",
        });
    }
}
