#pragma once

#include "Animation/AnimNodeBase.h"
#include "CoreMinimal.h"

#include "AnimNode_BrainPose.generated.h"

class UBrainComponent;

/**
 * The pose bridge: puts the rig's joint transforms, as UBrainComponent
 * publishes them after each fixed step, onto the skeleton.
 *
 * Blending already happened inside rigExec, so this node is usually the
 * whole graph. Bones the rig drives take the rig's pose; every other bone
 * takes the Source pose (the reference pose when Source is not linked),
 * which keeps engine-side extras (physics, look-at, IK after this node)
 * possible.
 *
 * Threads. PreUpdate runs on the game thread before the animation update:
 * it copies the component's newest published pose pair and the
 * interpolation weight into this node (UBrainComponent::CopyPoseForAnimation,
 * which reads the lock-free handoff). Update_AnyThread and
 * Evaluate_AnyThread then run, possibly on a worker thread, and read only
 * that copy; the engine never runs PreUpdate concurrently with them.
 *
 * Space. The rig's joints arrive in the skeletal mesh's component space
 * (rig asset space converted to Unreal's axes and units). RigToComponent
 * is applied on top for a mesh whose component space differs. Evaluation
 * interpolates the two last steps, then composes each driven bone's local
 * transform against its (driven or not) parent in the evaluated pose.
 */
USTRUCT(BlueprintInternalUseOnly)
struct USDBRAINRUNTIME_API FAnimNode_BrainPose : public FAnimNode_Base
{
    GENERATED_BODY()

    /** The pose for bones the rig does not drive. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Links")
    FPoseLink Source;

    /** Interpolate between the last two fixed steps by the brain's
     *  accumulator (off: show the last step as is). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PinHiddenByDefault))
    bool bInterpolate = true;

    /** Applied after the rig's pose, for a mesh whose component space is
     *  not the rig's asset space. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PinHiddenByDefault))
    FTransform RigToComponent = FTransform::Identity;

    FAnimNode_BrainPose();

    //~ Begin FAnimNode_Base
    virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
    virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
    virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
    virtual void Evaluate_AnyThread(FPoseContext& Output) override;
    virtual void GatherDebugData(FNodeDebugData& DebugData) override;
    virtual bool HasPreUpdate() const override { return true; }
    virtual void PreUpdate(const UAnimInstance* InAnimInstance) override;
    //~ End FAnimNode_Base

private:
    /** Rebuilds BoneToJoint for the bones of RequiredBones. */
    void BuildBoneMap(const FBoneContainer& RequiredBones);

    TWeakObjectPtr<UBrainComponent> Brain;

    /** Written in PreUpdate (game thread), read in Evaluate. */
    TArray<FTransform> PreviousPose;
    TArray<FTransform> CurrentPose;
    TArray<FName> JointBoneNames;
    float Alpha = 0.0f;
    uint64 Step = 0;
    bool bHasPose = false;
    uint32 JointNamesVersion = 0;

    /** Per compact bone: the rig joint driving it, or INDEX_NONE. */
    TArray<int32> BoneToJoint;
    uint32 MappedNamesVersion = MAX_uint32;
    uint16 MappedBoneSerial = 0;
    bool bBoneMapValid = false;
    int32 DrivenBoneCount = 0;
};
