#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/EngineTypes.h"

#include "BrainSensorMapping.generated.h"

/**
 * How one sensor filter tag (Sensor brain:filterTags) becomes an engine
 * query: the trace channel for line-of-sight and raycasts, the object types
 * an overlap looks for, and whether a found actor must also carry the tag
 * in its AActor::Tags.
 */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainSensorTagMapping
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sensors")
    FName Tag;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sensors")
    TEnumAsByte<ECollisionChannel> TraceChannel = ECC_Visibility;

    /** Object types an overlap (sight, hearing, proximity, nav target)
     *  collects; empty means Pawn and WorldDynamic. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sensors")
    TArray<TEnumAsByte<EObjectTypeQuery>> ObjectTypes;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sensors")
    bool bRequireActorTag = true;
};

/** Sensor filter tags to collision settings, for the world query bridge. */
UCLASS(BlueprintType)
class USDBRAINRUNTIME_API UBrainSensorMapping : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sensors")
    TArray<FBrainSensorTagMapping> Tags;

    /** The mapping for Tag, or null. */
    const FBrainSensorTagMapping* Find(FName Tag) const
    {
        return Tags.FindByPredicate([Tag](const FBrainSensorTagMapping& Mapping) { return Mapping.Tag == Tag; });
    }
};
