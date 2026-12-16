#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "BrainInputMapping.generated.h"

class UInputAction;

/** How an input action reaches its channel. */
UENUM(BlueprintType)
enum class EBrainInputSampling : uint8
{
    /** The action's current value is pushed on every fixed step (sticks,
     *  held buttons). */
    Held,
    /** One push on the next fixed step each time the action starts (a
     *  jump press), for Event and Bool channels. */
    Event,
};

/** One Enhanced Input action bound to one In channel. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainInputBinding
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    TObjectPtr<UInputAction> Action;

    /** The In channel's label. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    FName Channel;

    /** The source the push comes from (IntentSource label); None pushes
     *  from source 0. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    FName Source;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    EBrainInputSampling Sampling = EBrainInputSampling::Held;

    /** Multiplies the action's value component by component before the
     *  push (for example -1 on Y to flip a stick axis). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    FVector Scale = FVector::OneVector;
};

/**
 * Enhanced Input actions to brain channels. UBrainComponent::BindEnhancedInput
 * binds every entry on a player's UEnhancedInputComponent; held values are
 * then sampled once per fixed step, not per frame.
 */
UCLASS(BlueprintType)
class USDBRAINRUNTIME_API UBrainInputMapping : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
    TArray<FBrainInputBinding> Bindings;
};
