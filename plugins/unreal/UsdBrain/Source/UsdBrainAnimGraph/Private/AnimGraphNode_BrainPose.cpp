#include "AnimGraphNode_BrainPose.h"

#define LOCTEXT_NAMESPACE "UsdBrainAnimGraph"

FText UAnimGraphNode_BrainPose::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
    return LOCTEXT("BrainPoseTitle", "Brain Pose");
}

FText UAnimGraphNode_BrainPose::GetTooltipText() const
{
    return LOCTEXT("BrainPoseTooltip",
        "The rig pose the owner's usdBrain component published after its last fixed steps, interpolated. "
        "Bones the rig does not drive take the Source pose.");
}

FLinearColor UAnimGraphNode_BrainPose::GetNodeTitleColor() const
{
    return FLinearColor(0.2f, 0.6f, 0.4f);
}

FString UAnimGraphNode_BrainPose::GetNodeCategory() const
{
    return TEXT("usdBrain");
}

#undef LOCTEXT_NAMESPACE
