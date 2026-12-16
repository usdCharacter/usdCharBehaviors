#pragma once

#include "CoreMinimal.h"

#include "BrainTypes.generated.h"

/** A brain value's type, numbered as brain_value_type in brain_c.h. */
UENUM(BlueprintType)
enum class EBrainValueType : uint8
{
    Bool = 0,
    Int = 1,
    Float = 2,
    Float2 = 3,
    Float3 = 4,
    Quat = 5,
    Event = 6,
    Invalid = 255 UMETA(Hidden),
};

/** When an event output reached the engine, numbered as brain_event_phase. */
UENUM(BlueprintType)
enum class EBrainEventPhase : uint8
{
    /** An event without a window triggered. */
    Fire = 0,
    /** An event with a window triggered; its window is now open. */
    Open = 1,
    /** The window has run its length. */
    Close = 2,
};

/** What an output does, numbered as brain_output_kind. */
UENUM(BlueprintType)
enum class EBrainOutputKind : uint8
{
    RigBinding = 0,
    LayerDrive = 1,
    Event = 2,
    Locomotion = 3,
    Invalid = 255 UMETA(Hidden),
};

/** A sensor's kind, numbered as brain::SensorKind. */
UENUM(BlueprintType)
enum class EBrainSensorKind : uint8
{
    Sight = 0,
    Hearing = 1,
    NavQuery = 2,
    Raycast = 3,
    Proximity = 4,
    Invalid = 255 UMETA(Hidden),
};

/** The up axis a USD stage records (UsdGeom upAxis). */
UENUM(BlueprintType)
enum class EBrainUpAxis : uint8
{
    Y = 0,
    Z = 1,
};

/**
 * A value crossing between Blueprints and the brain. Only the field of the
 * value's type is read or written: bBool for Bool and Event, Int for Int,
 * Float, Float2, Float3 and Quat for the others.
 *
 * Values cross as they are: a Float3 is not converted between Unreal's axes
 * and the brain's. UBrainComponent::DirectionToBrain and its siblings do
 * that where a value is a direction or a position.
 */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainValue
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    EBrainValueType Type = EBrainValueType::Float;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    bool bBool = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    int32 Int = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    float Float = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    FVector2D Float2 = FVector2D::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    FVector Float3 = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain")
    FQuat Quat = FQuat::Identity;

    static FBrainValue MakeBool(bool bValue);
    static FBrainValue MakeEvent(bool bValue = true);
    static FBrainValue MakeInt(int32 Value);
    static FBrainValue MakeFloat(float Value);
    static FBrainValue MakeFloat2(const FVector2D& Value);
    static FBrainValue MakeFloat3(const FVector& Value);
    static FBrainValue MakeQuat(const FQuat& Value);

    /** The value as text, for logs and the debug display. */
    FString ToString() const;
};

/** One channel of a program, as the importer cached it. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainChannelInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Label;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainValueType Type = EBrainValueType::Invalid;

    /** True for an Out channel (read with GetOutChannel), false for In. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    bool bOut = false;
};

/** One slot of a program, as the importer cached it. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainSlotInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Label;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainValueType Type = EBrainValueType::Invalid;
};

/** One output of a program, as the importer cached it. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainOutputInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Label;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainOutputKind Kind = EBrainOutputKind::Invalid;
};

/** One tap of a program: the rig op output it reads and the slot it fills. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainTapInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Label;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    int32 RigOpOutput = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainValueType Type = EBrainValueType::Invalid;
};

/** One sensor of a program: what the world query bridge answers. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainSensorInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Label;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainSensorKind Kind = EBrainSensorKind::Invalid;

    /** Metres. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    float Range = 0.0f;

    /** Degrees, full angle. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    float Fov = 0.0f;

    /** The rig host input of the sensor's origin, or INDEX_NONE. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    int32 OriginInput = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainValueType ResultType = EBrainValueType::Invalid;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    int32 PeriodTicks = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    TArray<FName> FilterTags;
};

/** A brain event as the event bridge reports it. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FBrainEvent
{
    GENERATED_BODY()

    /** The event output's label. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    FName Name;

    /** The event output's index. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    int32 Output = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    EBrainEventPhase Phase = EBrainEventPhase::Fire;

    /** The values of the output's payload slots as of the tick. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    TArray<FBrainValue> Payload;

    /** The brain tick the event happened on. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain")
    int64 Tick = 0;
};
