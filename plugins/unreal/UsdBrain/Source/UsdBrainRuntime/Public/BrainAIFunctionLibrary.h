#pragma once

#include "BrainTypes.h"
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "BrainAIFunctionLibrary.generated.h"

class AController;
class UBrainComponent;

/**
 * The channel adapter for AI: what an AIController (or a behavior tree
 * task, or any controller) calls to drive the brain of the pawn it
 * possesses. Writes go through the brain's IntentSource named Source
 * (the AI source's label, e.g. "Ai"; None is source 0), so they
 * arbitrate against the player's by the sources' priorities. Held inputs
 * are pushed on every fixed step until cleared; the StateTree tasks in
 * UsdBrainStateTree do the same per state.
 */
UCLASS()
class USDBRAINRUNTIME_API UBrainAIFunctionLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** The UBrainComponent of the controller's pawn, or null. */
    UFUNCTION(BlueprintPure, Category = "Brain|AI")
    static UBrainComponent* GetControlledBrain(const AController* Controller);

    /** Holds Value on Channel from Source on the possessed pawn's brain. */
    UFUNCTION(BlueprintCallable, Category = "Brain|AI")
    static bool SetAIInput(const AController* Controller, FName Channel, const FBrainValue& Value, FName Source);

    UFUNCTION(BlueprintCallable, Category = "Brain|AI")
    static bool ClearAIInput(const AController* Controller, FName Channel, FName Source);

    /** One push (an event, a one-off value) for the next fixed step. */
    UFUNCTION(BlueprintCallable, Category = "Brain|AI")
    static bool PushAIInput(const AController* Controller, FName Channel, const FBrainValue& Value, FName Source);

    UFUNCTION(BlueprintCallable, Category = "Brain|AI")
    static bool SetAISourceEnabled(const AController* Controller, FName Source, bool bEnabled);

    UFUNCTION(BlueprintPure, Category = "Brain|AI")
    static bool IsControlledBrainInState(const AController* Controller, FName Machine, FName StateName);
};
