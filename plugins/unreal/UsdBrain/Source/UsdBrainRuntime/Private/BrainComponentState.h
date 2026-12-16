#pragma once

#include "CoreMinimal.h"

#include "Core/BrainCoreBasis.h"
#include "Core/BrainCoreClock.h"
#include "Core/BrainCoreInputs.h"
#include "Core/BrainCoreLabels.h"
#include "Core/BrainCorePoseHandoff.h"

#include "brain_rig_c.h"

#include <vector>

/** An event the brain emitted during a step, dispatched after it. */
struct FBrainQueuedEvent
{
    uint32 Output = 0;
    uint8 Phase = 0;
    TArray<brain_value> Payload;
};

/** What the world query bridge needs of one sensor, read at start. */
struct FBrainSensorBinding
{
    uint8 Kind = 0xff;
    float RangeMeters = 0.0f;
    float FovDegrees = 0.0f;
    uint32 OriginInput = BRAIN_NONE;
    uint8 ResultType = 0xff;
    TArray<FName> Tags;
};

/**
 * Everything UBrainComponent holds that is not a UPROPERTY: the native
 * handles and the engine-independent core. Owned by the component, used
 * only on the game thread.
 */
struct FBrainComponentState
{
    /** The rig and the brain bound to it (Rig and Driver are null for a
     *  program pinned to no rig, which then owns Brain). The program is
     *  loaded once and shared with the driver (OwnedProgram). */
    brain_rig* Rig = nullptr;
    brain_rig_driver* Driver = nullptr;
    brain_instance* Brain = nullptr;
    const brain_program* Program = nullptr;
    brain_program* OwnedProgram = nullptr;

    UsdBrainCore::FFixedStepClock Clock;
    UsdBrainCore::FInputLatch Inputs;
    /** Rig matrices: the rig asset's up axis and units. */
    UsdBrainCore::FBasis RigBasis;
    /** The brain's vectors: the rig's up axis, metres. */
    UsdBrainCore::FBasis BrainBasis;
    bool bUpIsZ = false;

    UsdBrainCore::FLabelIndex ChannelIndex;
    UsdBrainCore::FLabelIndex SourceIndex;
    UsdBrainCore::FLabelIndex SlotIndex;
    UsdBrainCore::FLabelIndex MachineIndex;
    UsdBrainCore::FLabelIndex StateIndex;
    TMap<FName, int32> ChannelCache;
    TMap<FName, int32> SourceCache;
    TMap<FName, int32> SlotCache;
    TMap<FName, int32> MachineCache;
    TMap<FName, int32> StateCache;

    TArray<uint8> ChannelTypes;
    TArray<bool> ChannelIsOut;
    TArray<FName> OutputNames;
    TArray<FBrainSensorBinding> Sensors;

    int32 PositionChannel = INDEX_NONE;
    int32 VelocityChannel = INDEX_NONE;
    int32 WriteBackSource = 0;

    /** Pose: the native matrices, the last two converted poses, and the
     *  handoff the anim nodes read through. */
    uint32 JointCount = 0;
    std::vector<double> JointMatrices;
    std::vector<UsdBrainCore::Xform> LastPose;
    std::vector<UsdBrainCore::Xform> NewPose;
    bool bHavePose = false;
    uint64 PublishSequence = 0;
    UsdBrainCore::FPoseHandoff PoseHandoff;

    /** Callbacks of the step in progress. */
    TArray<FBrainQueuedEvent> Events;
    bool bCapsuleThisStep = false;
    /** The latest capsule velocity, metres per second in character space,
     *  and whether the last step asked for one. */
    FVector CapsuleVelocity = FVector::ZeroVector;
    float CapsuleDeltaSeconds = 0.0f;
    bool bCapsuleActive = false;

    /** Rollback: steps before this tick count are resimulation. */
    uint64 ResimulateUntilTick = 0;
    uint64 ReportedRigFailures = 0;
};
