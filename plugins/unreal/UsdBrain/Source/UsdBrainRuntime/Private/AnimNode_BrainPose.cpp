#include "AnimNode_BrainPose.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "BonePose.h"
#include "BrainComponent.h"
#include "Core/BrainCoreMath.h"
#include "GameFramework/Actor.h"
#include "Misc/MemStack.h"

namespace
{
UsdBrainCore::Xform ToXform(const FTransform& Transform)
{
    UsdBrainCore::Xform Out;
    const FVector Translation = Transform.GetTranslation();
    const FQuat Rotation = Transform.GetRotation();
    const FVector Scale = Transform.GetScale3D();
    Out.Translation[0] = Translation.X;
    Out.Translation[1] = Translation.Y;
    Out.Translation[2] = Translation.Z;
    Out.Rotation[0] = Rotation.X;
    Out.Rotation[1] = Rotation.Y;
    Out.Rotation[2] = Rotation.Z;
    Out.Rotation[3] = Rotation.W;
    Out.Scale[0] = Scale.X;
    Out.Scale[1] = Scale.Y;
    Out.Scale[2] = Scale.Z;
    return Out;
}

FTransform FromXform(const UsdBrainCore::Xform& X)
{
    return FTransform(FQuat(X.Rotation[0], X.Rotation[1], X.Rotation[2], X.Rotation[3]),
        FVector(X.Translation[0], X.Translation[1], X.Translation[2]), FVector(X.Scale[0], X.Scale[1], X.Scale[2]));
}
} // namespace

FAnimNode_BrainPose::FAnimNode_BrainPose() = default;

void FAnimNode_BrainPose::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
    FAnimNode_Base::Initialize_AnyThread(Context);
    Source.Initialize(Context);
    bBoneMapValid = false;
}

void FAnimNode_BrainPose::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
    Source.CacheBones(Context);
    // The required bones changed (LOD, mesh): rebuild the map on the next
    // evaluation, which has the bone container and the joint names.
    bBoneMapValid = false;
}

void FAnimNode_BrainPose::Update_AnyThread(const FAnimationUpdateContext& Context)
{
    GetEvaluateGraphExposedInputs().Execute(Context);
    Source.Update(Context);
}

void FAnimNode_BrainPose::PreUpdate(const UAnimInstance* InAnimInstance)
{
    // Game thread: the only place this node touches the component.
    if (!Brain.IsValid() && InAnimInstance)
    {
        AActor* Owner = InAnimInstance->GetOwningActor();
        Brain = Owner ? Owner->FindComponentByClass<UBrainComponent>() : nullptr;
    }
    UBrainComponent* Component = Brain.Get();
    if (!Component)
    {
        bHasPose = false;
        return;
    }
    if (Component->GetJointNamesVersion() != JointNamesVersion)
    {
        JointBoneNames = Component->GetJointBoneNames();
        JointNamesVersion = Component->GetJointNamesVersion();
    }
    bHasPose = Component->CopyPoseForAnimation(PreviousPose, CurrentPose, Alpha, Step);
}

void FAnimNode_BrainPose::BuildBoneMap(const FBoneContainer& RequiredBones)
{
    const int32 BoneCount = RequiredBones.GetCompactPoseNumBones();
    BoneToJoint.Init(INDEX_NONE, BoneCount);
    TMap<FName, int32> JointByName;
    for (int32 Joint = 0; Joint < JointBoneNames.Num(); ++Joint)
    {
        JointByName.FindOrAdd(JointBoneNames[Joint], Joint);
    }
    const FReferenceSkeleton& RefSkeleton = RequiredBones.GetReferenceSkeleton();
    DrivenBoneCount = 0;
    for (int32 Bone = 0; Bone < BoneCount; ++Bone)
    {
        const FMeshPoseBoneIndex MeshIndex = RequiredBones.MakeMeshPoseIndex(FCompactPoseBoneIndex(Bone));
        const FName BoneName = RefSkeleton.GetBoneName(MeshIndex.GetInt());
        if (const int32* Joint = JointByName.Find(BoneName))
        {
            BoneToJoint[Bone] = *Joint;
            ++DrivenBoneCount;
        }
    }
    MappedNamesVersion = JointNamesVersion;
    MappedBoneSerial = RequiredBones.GetSerialNumber();
    bBoneMapValid = true;
}

void FAnimNode_BrainPose::Evaluate_AnyThread(FPoseContext& Output)
{
    Source.Evaluate(Output);
    if (!bHasPose || CurrentPose.Num() == 0)
    {
        return;
    }
    const FBoneContainer& RequiredBones = Output.Pose.GetBoneContainer();
    if (!bBoneMapValid || MappedNamesVersion != JointNamesVersion || MappedBoneSerial != RequiredBones.GetSerialNumber())
    {
        BuildBoneMap(RequiredBones);
    }
    const int32 BoneCount = Output.Pose.GetNumBones();
    if (DrivenBoneCount == 0 || BoneToJoint.Num() != BoneCount)
    {
        return;
    }

    FMemMark Mark(FMemStack::Get());
    const int32 JointCount = FMath::Min(CurrentPose.Num(), PreviousPose.Num());
    TArray<UsdBrainCore::Xform, TMemStackAllocator<>> RigComponent;
    RigComponent.SetNumUninitialized(JointCount);
    for (int32 Joint = 0; Joint < JointCount; ++Joint)
    {
        FTransform Joined = CurrentPose[Joint];
        if (bInterpolate)
        {
            Joined.Blend(PreviousPose[Joint], CurrentPose[Joint], Alpha);
        }
        RigComponent[Joint] = ToXform(Joined * RigToComponent);
    }

    TArray<int32, TMemStackAllocator<>> Parents;
    TArray<int32, TMemStackAllocator<>> JointOfBone;
    TArray<UsdBrainCore::Xform, TMemStackAllocator<>> RefLocal;
    TArray<UsdBrainCore::Xform, TMemStackAllocator<>> Local;
    TArray<UsdBrainCore::Mat4, TMemStackAllocator<>> Scratch;
    Parents.SetNumUninitialized(BoneCount);
    JointOfBone.SetNumUninitialized(BoneCount);
    RefLocal.SetNumUninitialized(BoneCount);
    Local.SetNumUninitialized(BoneCount);
    Scratch.SetNumUninitialized(BoneCount);
    for (const FCompactPoseBoneIndex BoneIndex : Output.Pose.ForEachBoneIndex())
    {
        const int32 Bone = BoneIndex.GetInt();
        Parents[Bone] = Output.Pose.GetParentBoneIndex(BoneIndex).GetInt();
        const int32 Joint = BoneToJoint[Bone];
        JointOfBone[Bone] = Joint < JointCount ? Joint : INDEX_NONE;
        RefLocal[Bone] = ToXform(Output.Pose[BoneIndex]);
    }
    UsdBrainCore::ComposeLocalPose(static_cast<uint32>(BoneCount), Parents.GetData(), RefLocal.GetData(), JointOfBone.GetData(),
        RigComponent.GetData(), Scratch.GetData(), Local.GetData());
    for (const FCompactPoseBoneIndex BoneIndex : Output.Pose.ForEachBoneIndex())
    {
        const int32 Bone = BoneIndex.GetInt();
        if (JointOfBone[Bone] != INDEX_NONE)
        {
            FTransform& Target = Output.Pose[BoneIndex];
            Target = FromXform(Local[Bone]);
            Target.NormalizeRotation();
        }
    }
}

void FAnimNode_BrainPose::GatherDebugData(FNodeDebugData& DebugData)
{
    FString DebugLine = DebugData.GetNodeName(this);
    DebugLine += FString::Printf(TEXT("(step %llu, alpha %.2f, %d joints, %d bones driven)"), static_cast<unsigned long long>(Step),
        Alpha, CurrentPose.Num(), DrivenBoneCount);
    DebugData.AddDebugItem(DebugLine);
    Source.GatherDebugData(DebugData);
}
