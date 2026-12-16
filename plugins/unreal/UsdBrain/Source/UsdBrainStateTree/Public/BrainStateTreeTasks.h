#pragma once

#include "BrainTypes.h"
#include "CoreMinimal.h"
#include "StateTreeConditionBase.h"
#include "StateTreeTaskBase.h"

#include "BrainStateTreeTasks.generated.h"

class AActor;

USTRUCT()
struct USDBRAINSTATETREE_API FBrainSetInputTaskInstanceData
{
    GENERATED_BODY()

    /** The actor whose UBrainComponent is written (the AI's pawn). */
    UPROPERTY(EditAnywhere, Category = "Context")
    TObjectPtr<AActor> Actor = nullptr;

    /** The In channel's label. */
    UPROPERTY(EditAnywhere, Category = "Parameter")
    FName Channel;

    /** The IntentSource's label; None is source 0. */
    UPROPERTY(EditAnywhere, Category = "Parameter")
    FName Source = TEXT("Ai");

    /** Bindable: the value to hold while the state is active. */
    UPROPERTY(EditAnywhere, Category = "Input")
    FBrainValue Value;

    /** Push the value once on entering instead of holding it. */
    UPROPERTY(EditAnywhere, Category = "Parameter")
    bool bOnce = false;
};

/**
 * Holds a brain channel at a value while its state is active: the AI's
 * side of the channel adapter. Entering sets the held input (pushed on
 * every fixed step), each tick refreshes it from the bound Value, and
 * exiting clears it. With bOnce, one push on entering instead.
 */
USTRUCT(meta = (DisplayName = "Brain Set Input", Category = "usdBrain"))
struct USDBRAINSTATETREE_API FBrainSetInputTask : public FStateTreeTaskCommonBase
{
    GENERATED_BODY()

    using FInstanceDataType = FBrainSetInputTaskInstanceData;

    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
    virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
    virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct USDBRAINSTATETREE_API FBrainReadOutChannelTaskInstanceData
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Context")
    TObjectPtr<AActor> Actor = nullptr;

    /** The Out channel's label. */
    UPROPERTY(EditAnywhere, Category = "Parameter")
    FName Channel;

    /** The channel's value as of the brain's last fixed step. */
    UPROPERTY(EditAnywhere, Category = "Output")
    FBrainValue Value;

    /** False while the channel cannot be read (no brain, no such channel). */
    UPROPERTY(EditAnywhere, Category = "Output")
    bool bValid = false;
};

/** Reads a brain Out channel every tick into its Value output, for other
 *  tasks and conditions to bind to. Runs until the state exits. */
USTRUCT(meta = (DisplayName = "Brain Read Out Channel", Category = "usdBrain"))
struct USDBRAINSTATETREE_API FBrainReadOutChannelTask : public FStateTreeTaskCommonBase
{
    GENERATED_BODY()

    using FInstanceDataType = FBrainReadOutChannelTaskInstanceData;

    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
    virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
};

USTRUCT()
struct USDBRAINSTATETREE_API FBrainInStateConditionInstanceData
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Context")
    TObjectPtr<AActor> Actor = nullptr;

    UPROPERTY(EditAnywhere, Category = "Parameter")
    FName Machine;

    UPROPERTY(EditAnywhere, Category = "Parameter")
    FName State;
};

/** True while the brain's state machine Machine is in State. */
USTRUCT(meta = (DisplayName = "Brain In State", Category = "usdBrain"))
struct USDBRAINSTATETREE_API FBrainInStateCondition : public FStateTreeConditionCommonBase
{
    GENERATED_BODY()

    using FInstanceDataType = FBrainInStateConditionInstanceData;

    /** Inverts the result. */
    UPROPERTY(EditAnywhere, Category = "Parameter")
    bool bInvert = false;

    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
