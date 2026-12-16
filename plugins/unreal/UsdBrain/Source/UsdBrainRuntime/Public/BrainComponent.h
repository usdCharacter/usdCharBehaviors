#pragma once

#include "BrainInputMapping.h"
#include "BrainTypes.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Templates/PimplPtr.h"

#include "BrainComponent.generated.h"

class UBrainInputMapping;
class UBrainProgramAsset;
class UBrainSensorMapping;
class UEnhancedInputComponent;
class USceneComponent;
struct FBrainComponentState;
struct FInputActionInstance;

/** How the root motion bridge hands the brain's capsule velocity to the
 *  owner's movement. */
UENUM(BlueprintType)
enum class EBrainRootMotionMode : uint8
{
    /** UCharacterMovementComponent::RequestDirectMove with the velocity,
     *  re-issued every frame until the next fixed step. The movement
     *  component resolves collisions, slopes and steps. Not replicated by
     *  the character's client prediction: for an autonomous proxy in a
     *  networked game use AddInputVector. */
    RequestDirectMove,
    /** APawn::AddMovementInput along the velocity, scaled by its speed over
     *  the movement component's max speed: goes through the movement
     *  component's acceleration and client prediction like player input. */
    AddInputVector,
    /** Only OnCapsuleVelocity is broadcast. */
    None,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBrainEventDelegate, const FBrainEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBrainGameplayEventDelegate, FGameplayTag, Tag, const FBrainEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBrainSteppedDelegate, int64, Tick);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBrainCapsuleDelegate, FVector, WorldVelocity, float, DeltaSeconds);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBrainFailedDelegate, const FString&, Reason);

/**
 * Runs one usdBrain program against its rig on the owning actor: the
 * channel adapter, the tick driver and the root motion, event and world
 * query bridges; FAnimNode_BrainPose reads the pose it publishes.
 *
 * Tick driver. TickComponent (tick group TG_PrePhysics) accumulates frame
 * time and runs whole fixed steps of 1 / tick rate seconds, at most
 * MaxStepsPerFrame per frame (the rest of a backlog is dropped, so a hitch
 * slows the brain down instead of making it spiral). BeginPlay makes the
 * owner's CharacterMovementComponent and every SkeletalMeshComponent tick
 * after this component, so movement sees this frame's velocity and the
 * animation reads this frame's pose. One fixed step:
 *
 *   1. sample inputs: Enhanced Input held values, the position and
 *      velocity write-back channels, then every queued and held push;
 *   2. brain_tick, during which move_capsule, emit_event and query_sensor
 *      arrive (world queries run here, synchronously);
 *   3. the rig executes with the inputs the brain wrote, and its op
 *      outputs are fed back as taps for the next step;
 *   4. the rig's joint matrices are converted to Unreal's convention and
 *      published for animation; queued events are broadcast.
 *
 * Threads. Everything here runs on the game thread. The brain instance is
 * used only from it; the anim node copies the published pose on the game
 * thread too (in its PreUpdate) and evaluates from its own copy on a
 * worker. Pushes made from inside a brain callback (a Blueprint sensor
 * override, an event handler) are queued for the next step.
 */
UCLASS(ClassGroup = (Animation), BlueprintType, meta = (BlueprintSpawnableComponent))
class USDBRAINRUNTIME_API UBrainComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UBrainComponent();

    //~ Begin UActorComponent
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void BeginDestroy() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    //~ End UActorComponent

    /** The program to run. Its Rig is the rig it runs against. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain")
    TObjectPtr<UBrainProgramAsset> Program;

    /** Use the program's authored seed (BrainRoot brain:seed); otherwise Seed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain")
    bool bUseProgramSeed = true;

    /** The seed of the random ops when bUseProgramSeed is off. Two brains
     *  with the same program, seed and inputs run bit for bit alike. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain", meta = (EditCondition = "!bUseProgramSeed"))
    int64 Seed = 0;

    /** Start the brain in BeginPlay. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain")
    bool bAutoStart = true;

    /** Fixed steps one frame may run at most; a longer backlog is dropped. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Tick", meta = (ClampMin = "1", ClampMax = "64"))
    int32 MaxStepsPerFrame = 4;

    /** Enhanced Input actions to channels, bound by BindEnhancedInput. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Input")
    TObjectPtr<UBrainInputMapping> InputMapping;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Root Motion")
    EBrainRootMotionMode RootMotionMode = EBrainRootMotionMode::RequestDirectMove;

    /** With RequestDirectMove: the movement component takes the velocity as
     *  it is (bRequestedMoveUseAcceleration off), since the brain already
     *  limited speed and acceleration. Max speed still clamps it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Root Motion")
    bool bExactRequestedVelocity = true;

    /** A Float3 In channel that receives the owner's world position every
     *  step (metres, the brain's axes), or None. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Root Motion")
    FName PositionChannel;

    /** A Float3 In channel that receives the owner's velocity every step
     *  (metres per second, in the rig's character space), or None. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Root Motion")
    FName VelocityChannel;

    /** The source the write-back channels push from; None is source 0. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Root Motion")
    FName WriteBackSource;

    /** Gameplay tags for event outputs, by event label. A tagged event is
     *  also broadcast on OnBrainGameplayEvent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Events")
    TMap<FName, FGameplayTag> EventTags;

    /** Also send tagged events to the owner's ability system as gameplay
     *  events (UAbilitySystemBlueprintLibrary::SendGameplayEventToActor),
     *  with the first Float payload as EventMagnitude. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Events")
    bool bSendGameplayEvents = false;

    /** Sensor filter tags to collision settings. Without an entry a tag
     *  traces DefaultTraceChannel and must be in the found actor's Tags. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Sensors")
    TObjectPtr<UBrainSensorMapping> SensorMapping;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain|Sensors")
    TEnumAsByte<ECollisionChannel> DefaultTraceChannel = ECC_Visibility;

    /** Draw each sensor query for a moment (development builds). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain|Sensors")
    bool bDrawSensorDebug = false;

    /** While AdvanceFixedSteps resimulates after a RestoreSnapshot, drop
     *  events and capsule velocities instead of acting on them again. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brain|Rollback")
    bool bSuppressCallbacksWhileResimulating = true;

    /** An event output fired, opened or closed (after the step's tick). */
    UPROPERTY(BlueprintAssignable, Category = "Brain|Events")
    FBrainEventDelegate OnBrainEvent;

    /** A tagged event output fired, opened or closed. */
    UPROPERTY(BlueprintAssignable, Category = "Brain|Events")
    FBrainGameplayEventDelegate OnBrainGameplayEvent;

    /** A fixed step finished. */
    UPROPERTY(BlueprintAssignable, Category = "Brain")
    FBrainSteppedDelegate OnStepped;

    /** The brain asked for a capsule velocity (world space, cm/s). */
    UPROPERTY(BlueprintAssignable, Category = "Brain|Root Motion")
    FBrainCapsuleDelegate OnCapsuleVelocity;

    /** The brain or the rig failed and the component stopped. */
    UPROPERTY(BlueprintAssignable, Category = "Brain")
    FBrainFailedDelegate OnFailed;

    /** Creates the native brain and rig from Program. False (and logged)
     *  when the library, the program or the rig refuses. */
    UFUNCTION(BlueprintCallable, Category = "Brain")
    bool StartBrain();

    /** Frees the native brain and rig. */
    UFUNCTION(BlueprintCallable, Category = "Brain")
    void StopBrain();

    UFUNCTION(BlueprintPure, Category = "Brain")
    bool IsRunning() const;

    /** Fixed steps run so far (brain_tick_count). */
    UFUNCTION(BlueprintPure, Category = "Brain")
    int64 GetTickCount() const;

    /** The fraction of a step since the last one, the pose interpolation
     *  weight. */
    UFUNCTION(BlueprintPure, Category = "Brain")
    float GetInterpolationAlpha() const;

    // --- Channel adapter ---------------------------------------------------

    /** The index of a channel, source, slot, machine or state label, or
     *  INDEX_NONE. Resolved once per name and cached. */
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindChannel(FName Label) const;
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindSource(FName Label) const;
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindSlot(FName Label) const;
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindMachine(FName Label) const;
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindState(FName Label) const;
    /** A rig host input by its attribute path. */
    UFUNCTION(BlueprintPure, Category = "Brain|Lookup")
    int32 FindRigInput(const FString& Path) const;

    /**
     * Queues one push of Value on In channel Channel from Source, for the
     * next fixed step only. False when the channel is not an In channel of
     * that value type or the source does not exist. Held inputs (sticks)
     * belong in SetHeldInput, which pushes on every step.
     */
    bool PushInput(int32 Channel, const FBrainValue& Value, int32 Source = 0);
    bool PushInput(int32 Channel, bool bValue, int32 Source = 0);
    bool PushInput(int32 Channel, int32 Value, int32 Source = 0);
    bool PushInput(int32 Channel, float Value, int32 Source = 0);
    bool PushInput(int32 Channel, const FVector2D& Value, int32 Source = 0);
    bool PushInput(int32 Channel, const FVector& Value, int32 Source = 0);
    bool PushInput(int32 Channel, const FQuat& Value, int32 Source = 0);

    /** Pushes Value on every fixed step until ClearHeldInput. */
    bool SetHeldInput(int32 Channel, const FBrainValue& Value, int32 Source = 0);
    bool ClearHeldInput(int32 Channel, int32 Source = 0);

    UFUNCTION(BlueprintCallable, Category = "Brain|Input", meta = (DisplayName = "Push Input (Index)"))
    bool PushInputByIndex(int32 Channel, const FBrainValue& Value, int32 Source = 0);

    /** One push for the next step, by channel and source label (None: source 0). */
    UFUNCTION(BlueprintCallable, Category = "Brain|Input", meta = (DisplayName = "Push Input"))
    bool PushInputByName(FName Channel, const FBrainValue& Value, FName Source);

    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool PushBool(FName Channel, bool bValue, FName Source);
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool PushFloat(FName Channel, float Value, FName Source);
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool PushVector2D(FName Channel, FVector2D Value, FName Source);
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool PushVector(FName Channel, FVector Value, FName Source);
    /** One Event push on the next step. */
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool TriggerEvent(FName Channel, FName Source);

    UFUNCTION(BlueprintCallable, Category = "Brain|Input", meta = (DisplayName = "Set Held Input"))
    bool SetHeldInputByName(FName Channel, const FBrainValue& Value, FName Source);
    UFUNCTION(BlueprintCallable, Category = "Brain|Input", meta = (DisplayName = "Clear Held Input"))
    bool ClearHeldInputByName(FName Channel, FName Source);

    /** Turns an IntentSource on or off from the next step. */
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool SetSourceEnabled(FName Source, bool bEnabled);
    UFUNCTION(BlueprintPure, Category = "Brain|Input")
    bool IsSourceEnabled(FName Source) const;

    /** Direct manipulation: holds rig input RigInput at Value from the next
     *  step (bHeld true), or releases it (bHeld false, Value ignored). */
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    bool PushDrag(int32 RigInput, const FBrainValue& Value, bool bHeld);

    /** Binds InputMapping's actions on an Enhanced Input component (a
     *  player controller's or pawn's InputComponent). Held actions are then
     *  sampled once per fixed step, events latched until the next step. */
    UFUNCTION(BlueprintCallable, Category = "Brain|Input")
    void BindEnhancedInput(UEnhancedInputComponent* InputComponent);

    // --- Reading the brain -------------------------------------------------

    /** An Out channel's value as of the last step. */
    UFUNCTION(BlueprintCallable, Category = "Brain|Read")
    bool GetOutChannel(FName Channel, FBrainValue& OutValue) const;

    /** A slot's value as of the last step (debugging). */
    UFUNCTION(BlueprintCallable, Category = "Brain|Read")
    bool GetSlotValue(FName Slot, FBrainValue& OutValue) const;

    /** The active state of a machine, or None while it is not running. */
    UFUNCTION(BlueprintPure, Category = "Brain|Read")
    FName GetActiveState(FName Machine) const;

    UFUNCTION(BlueprintPure, Category = "Brain|Read")
    bool IsInState(FName Machine, FName StateName) const;

    // --- Coordinate helpers ------------------------------------------------

    /** A world direction (Unreal axes) in the brain's character space
     *  (the rig's axes, relative to the driven skeletal mesh). */
    UFUNCTION(BlueprintPure, Category = "Brain|Conventions")
    FVector DirectionToBrain(const FVector& WorldDirection) const;
    UFUNCTION(BlueprintPure, Category = "Brain|Conventions")
    FVector DirectionFromBrain(const FVector& BrainDirection) const;
    /** A world position in centimetres to the brain's world convention
     *  (metres, the rig's axes), as PositionChannel receives it. */
    UFUNCTION(BlueprintPure, Category = "Brain|Conventions")
    FVector PositionToBrain(const FVector& WorldPosition) const;

    // --- Rollback ----------------------------------------------------------

    /** The brain's whole state as bytes (brain_snapshot). False on a failed
     *  or stopped brain. */
    UFUNCTION(BlueprintCallable, Category = "Brain|Rollback")
    bool SaveSnapshot(TArray<uint8>& OutBytes) const;

    /**
     * Restores a snapshot of this program and seed and hands back to the
     * rig the inputs the abandoned steps had set (brain_pending_rig_resets).
     * The rig is not evaluated and no tap is fed: the snapshot already
     * holds the taps fed after its step, and the next step rewrites every
     * input the restored state holds. Take snapshots between steps (after
     * OnStepped). Not allowed from inside a brain callback. Queued pushes
     * are dropped; held inputs stay. Until the brain is back at the tick it
     * was at before the restore, steps count as resimulation (see
     * bSuppressCallbacksWhileResimulating).
     */
    UFUNCTION(BlueprintCallable, Category = "Brain|Rollback")
    bool RestoreSnapshot(const TArray<uint8>& Bytes);

    /**
     * Runs Count fixed steps now, without frame time: the resimulation
     * after RestoreSnapshot. Push each step's inputs from OnStepped or
     * between calls of Count 1. Returns the steps run.
     */
    UFUNCTION(BlueprintCallable, Category = "Brain|Rollback")
    int32 AdvanceFixedSteps(int32 Count);

    // --- Pose bridge (game thread) -----------------------------------------

    /**
     * Copies the newest published pose pair: each rig joint's transform in
     * the skeletal mesh's component space (Unreal axes, centimetres) after
     * the previous and the last fixed step, and the interpolation weight
     * between them. False before the first step. Game thread only.
     */
    bool CopyPoseForAnimation(TArray<FTransform>& OutPrevious, TArray<FTransform>& OutCurrent, float& OutAlpha,
        uint64& OutStep);

    /** The skeleton bone each rig joint drives, in joint order. */
    const TArray<FName>& GetJointBoneNames() const { return JointBoneNames; }

    /** Changes whenever the joint list does (a new rig started). */
    uint32 GetJointNamesVersion() const { return JointNamesVersion; }

    /** Text lines for ShowDebug UsdBrain: active states, channels, slots. */
    void GetDebugLines(TArray<FString>& OutLines) const;

    /**
     * World query bridge. Answers sensor Sensor for the brain: fill Result
     * (its Type is preset to the sensor's result type) and Confidence and
     * return true, or return false for no answer. The default runs line
     * traces, overlaps and navigation queries by the sensor's kind (see
     * the README). Runs inside the brain's tick: the answer lands in the
     * sensor's slot on the next step. Override for game-specific senses;
     * keep it a function of world state for deterministic replays.
     */
    UFUNCTION(BlueprintNativeEvent, Category = "Brain|Sensors")
    bool AnswerSensor(int32 Sensor, FBrainValue& Result, float& Confidence);

protected:
    virtual bool AnswerSensor_Implementation(int32 Sensor, FBrainValue& Result, float& Confidence);

private:
    friend struct FBrainComponentCallbacks;

    /** One fixed step; false when the brain or rig failed (it stops). */
    bool RunFixedStep();
    void SampleEnhancedInput();
    void PushWriteBackChannels();
    void PublishPose();
    void DispatchQueuedEvents();
    void ApplyRootMotion();
    void Fail(const FString& Reason);
    void SetupTickOrder();
    USceneComponent* GetCharacterSpaceComponent() const;
    int32 ResolveSource(FName Source) const;
    bool ValidateInput(int32 Channel, const FBrainValue& Value, int32 Source) const;
    void HandleEventAction(const FInputActionInstance& Instance);
    void FreeNative();

    /** Native handles and the engine-independent core; see
     *  BrainComponentState.h. A TPimplPtr, so the type stays private to the
     *  module's .cpp files (it destroys an incomplete type correctly).
     *  Mutable: the const lookups fill its name caches. */
    mutable TPimplPtr<FBrainComponentState> State;

    UPROPERTY(Transient)
    TArray<FName> JointBoneNames;

    uint32 JointNamesVersion = 0;

    UPROPERTY(Transient)
    TWeakObjectPtr<UEnhancedInputComponent> BoundInputComponent;

    /** InputMapping's bindings as BindEnhancedInput bound them. */
    UPROPERTY(Transient)
    TArray<FBrainInputBinding> BoundBindings;

    bool bInsideStep = false;
    bool bStopRequested = false;
    bool bResimulating = false;
};
