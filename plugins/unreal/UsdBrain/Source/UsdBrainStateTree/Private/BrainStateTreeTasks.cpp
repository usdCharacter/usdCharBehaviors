#include "BrainStateTreeTasks.h"

#include "BrainComponent.h"
#include "GameFramework/Actor.h"
#include "StateTreeExecutionContext.h"

namespace
{
UBrainComponent* FindBrain(AActor* Actor)
{
    return Actor ? Actor->FindComponentByClass<UBrainComponent>() : nullptr;
}
} // namespace

EStateTreeRunStatus FBrainSetInputTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
    FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
    UBrainComponent* Brain = FindBrain(InstanceData.Actor);
    if (!Brain)
    {
        return EStateTreeRunStatus::Failed;
    }
    const bool bAccepted = InstanceData.bOnce
                               ? Brain->PushInputByName(InstanceData.Channel, InstanceData.Value, InstanceData.Source)
                               : Brain->SetHeldInputByName(InstanceData.Channel, InstanceData.Value, InstanceData.Source);
    if (!bAccepted)
    {
        return EStateTreeRunStatus::Failed;
    }
    return InstanceData.bOnce ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FBrainSetInputTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
    FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
    if (InstanceData.bOnce)
    {
        return EStateTreeRunStatus::Succeeded;
    }
    UBrainComponent* Brain = FindBrain(InstanceData.Actor);
    // The bound Value may change while the state is active.
    if (!Brain || !Brain->SetHeldInputByName(InstanceData.Channel, InstanceData.Value, InstanceData.Source))
    {
        return EStateTreeRunStatus::Failed;
    }
    return EStateTreeRunStatus::Running;
}

void FBrainSetInputTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
    FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
    if (UBrainComponent* Brain = FindBrain(InstanceData.Actor))
    {
        Brain->ClearHeldInputByName(InstanceData.Channel, InstanceData.Source);
    }
}

EStateTreeRunStatus FBrainReadOutChannelTask::EnterState(FStateTreeExecutionContext& Context,
    const FStateTreeTransitionResult& Transition) const
{
    return Tick(Context, 0.0f);
}

EStateTreeRunStatus FBrainReadOutChannelTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
    FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
    const UBrainComponent* Brain = FindBrain(InstanceData.Actor);
    InstanceData.bValid = Brain && Brain->GetOutChannel(InstanceData.Channel, InstanceData.Value);
    return EStateTreeRunStatus::Running;
}

bool FBrainInStateCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
    const FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
    const UBrainComponent* Brain = FindBrain(InstanceData.Actor);
    const bool bInState = Brain && Brain->IsInState(InstanceData.Machine, InstanceData.State);
    return bInState != bInvert;
}
