#pragma once

#include "AnimGraphNode_Base.h"
#include "AnimNode_BrainPose.h"
#include "CoreMinimal.h"

#include "AnimGraphNode_BrainPose.generated.h"

/** "Brain Pose" in the Animation Blueprint graph: the editor side of
 *  FAnimNode_BrainPose. */
UCLASS(MinimalAPI)
class UAnimGraphNode_BrainPose : public UAnimGraphNode_Base
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "Settings")
    FAnimNode_BrainPose Node;

    //~ Begin UEdGraphNode
    virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
    virtual FText GetTooltipText() const override;
    virtual FLinearColor GetNodeTitleColor() const override;
    //~ End UEdGraphNode

    //~ Begin UAnimGraphNode_Base
    virtual FString GetNodeCategory() const override;
    //~ End UAnimGraphNode_Base
};
