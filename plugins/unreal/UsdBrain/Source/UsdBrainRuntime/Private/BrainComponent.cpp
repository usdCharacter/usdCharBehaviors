#include "BrainComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "Abilities/GameplayAbilityTypes.h"
#include "BrainComponentState.h"
#include "BrainInputMapping.h"
#include "BrainProgramAsset.h"
#include "BrainValueConversion.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/Paths.h"
#include "RigProgramAsset.h"
#include "UsdBrainRuntimeModule.h"

namespace
{
using namespace UsdBrainCore;

FTransform ToTransform(const Xform& X)
{
    return FTransform(FQuat(X.Rotation[0], X.Rotation[1], X.Rotation[2], X.Rotation[3]),
        FVector(X.Translation[0], X.Translation[1], X.Translation[2]),
        FVector(X.Scale[0], X.Scale[1], X.Scale[2]));
}

FConvention MakeConvention(EBrainUpAxis UpAxis, double MetersPerUnit)
{
    FConvention Convention;
    Convention.UpAxis = UpAxis == EBrainUpAxis::Z ? EUpAxis::Z : EUpAxis::Y;
    Convention.MetersPerUnit = MetersPerUnit > 0.0 ? MetersPerUnit : 1.0;
    return Convention;
}

/** Labels of a program table, for FLabelIndex::Build. */
template <typename LabelFn>
void BuildIndex(FLabelIndex& Index, uint32 Count, LabelFn Label)
{
    std::vector<const char*> Labels(Count);
    for (uint32 Entry = 0; Entry < Count; ++Entry)
    {
        Labels[Entry] = Label(Entry);
    }
    Index.Build(Labels.data(), Count);
}

/** A cached FName lookup through an FLabelIndex. */
int32 LookUp(const FLabelIndex& Index, TMap<FName, int32>& Cache, FName Label)
{
    if (Label.IsNone())
    {
        return INDEX_NONE;
    }
    if (const int32* Found = Cache.Find(Label))
    {
        return *Found;
    }
    const FTCHARToUTF8 Utf8(*Label.ToString());
    const uint32 Entry = Index.Find(Utf8.Get());
    const int32 Result = Entry == FLabelIndex::None ? INDEX_NONE : static_cast<int32>(Entry);
    Cache.Add(Label, Result);
    return Result;
}

int PushToBrain(void* Context, uint32_t Channel, uint32_t Source, const brain_value& Value)
{
    return brain_push_input_from(static_cast<brain_instance*>(Context), Channel, Source, &Value);
}
} // namespace

/** The brain_host callbacks: ctx is the UBrainComponent. Called only inside
 *  brain_tick, on the game thread. */
struct FBrainComponentCallbacks
{
    static int BRAIN_C_CALL QuerySensor(void* Ctx, uint32_t Sensor, brain_value* Result, float* Confidence)
    {
        UBrainComponent* Self = static_cast<UBrainComponent*>(Ctx);
        if (!Self->State || Sensor >= static_cast<uint32_t>(Self->State->Sensors.Num()))
        {
            return 0;
        }
        FBrainValue Answer = UsdBrain::FromNative(*Result);
        float AnswerConfidence = *Confidence;
        if (!Self->AnswerSensor(static_cast<int32>(Sensor), Answer, AnswerConfidence))
        {
            return 0;
        }
        const brain_value Native = UsdBrain::ToNative(Answer);
        if (Native.type != Result->type)
        {
            return 0;
        }
        *Result = Native;
        *Confidence = AnswerConfidence;
        return 1;
    }

    static void BRAIN_C_CALL EmitEvent(void* Ctx, uint32_t Event, uint8_t Phase, const brain_value* Payload,
        size_t PayloadCount)
    {
        UBrainComponent* Self = static_cast<UBrainComponent*>(Ctx);
        if (!Self->State || (Self->bResimulating && Self->bSuppressCallbacksWhileResimulating))
        {
            return;
        }
        FBrainQueuedEvent& Queued = Self->State->Events.AddDefaulted_GetRef();
        Queued.Output = Event;
        Queued.Phase = Phase;
        Queued.Payload.Append(Payload, static_cast<int32>(PayloadCount));
    }

    static void BRAIN_C_CALL MoveCapsule(void* Ctx, const float Velocity[3], float DeltaSeconds)
    {
        UBrainComponent* Self = static_cast<UBrainComponent*>(Ctx);
        if (!Self->State)
        {
            return;
        }
        Self->State->bCapsuleThisStep = true;
        Self->State->CapsuleVelocity = FVector(Velocity[0], Velocity[1], Velocity[2]);
        Self->State->CapsuleDeltaSeconds = DeltaSeconds;
    }
};

UBrainComponent::UBrainComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UBrainComponent::BeginPlay()
{
    Super::BeginPlay();
    SetupTickOrder();
    if (bAutoStart)
    {
        StartBrain();
    }
}

void UBrainComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (AActor* Owner = GetOwner())
    {
        for (UActorComponent* Component : Owner->GetComponents())
        {
            if (Component && Component != this)
            {
                Component->RemoveTickPrerequisiteComponent(this);
            }
        }
    }
    bStopRequested = false;
    FreeNative();
    Super::EndPlay(EndPlayReason);
}

void UBrainComponent::BeginDestroy()
{
    FreeNative();
    Super::BeginDestroy();
}

void UBrainComponent::SetupTickOrder()
{
    AActor* Owner = GetOwner();
    if (!Owner)
    {
        return;
    }
    // Movement and the skeletal meshes (whose tick runs the animation)
    // tick after the brain, so both see this frame's steps.
    for (UActorComponent* Component : Owner->GetComponents())
    {
        if (Component && Component != this &&
            (Component->IsA<UCharacterMovementComponent>() || Component->IsA<USkeletalMeshComponent>()))
        {
            Component->AddTickPrerequisiteComponent(this);
        }
    }
    if (RootMotionMode == EBrainRootMotionMode::RequestDirectMove && bExactRequestedVelocity)
    {
        if (ACharacter* Character = Cast<ACharacter>(Owner))
        {
            if (UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
            {
                Movement->bRequestedMoveUseAcceleration = false;
            }
        }
    }
}

bool UBrainComponent::StartBrain()
{
    if (bInsideStep)
    {
        UE_LOG(LogUsdBrain, Warning, TEXT("%s: StartBrain from inside a brain callback is ignored"), *GetPathName());
        return false;
    }
    FreeNative();
    if (!FUsdBrainRuntimeModule::IsNativeLibraryLoaded())
    {
        Fail(FUsdBrainRuntimeModule::GetNativeLibraryError());
        return false;
    }
    if (!Program || Program->ProgramBytes.Num() == 0)
    {
        Fail(TEXT("no program asset, or an empty one"));
        return false;
    }

    State = MakePimpl<FBrainComponentState>();
    brain_host Host;
    FMemory::Memzero(&Host, sizeof(Host));
    Host.struct_size = sizeof(brain_host);
    Host.ctx = this;
    Host.query_sensor = &FBrainComponentCallbacks::QuerySensor;
    Host.emit_event = &FBrainComponentCallbacks::EmitEvent;
    Host.move_capsule = &FBrainComponentCallbacks::MoveCapsule;
    const uint64 NativeSeed = static_cast<uint64>(Seed);

    const URigProgramAsset* RigAsset = Program->Rig;
    char* Error = nullptr;
    if (RigAsset)
    {
        State->Rig = brain_rig_open(RigAsset->RigBytes.GetData(), static_cast<size_t>(RigAsset->RigBytes.Num()), &Error);
        if (!State->Rig)
        {
            Fail(FString::Printf(TEXT("rig %s: %s"), *RigAsset->GetName(), *UsdBrain::TakeNativeError(Error, TEXT("refused"))));
            return false;
        }
        State->OwnedProgram = brain_load(Program->ProgramBytes.GetData(), static_cast<size_t>(Program->ProgramBytes.Num()), &Error);
        if (!State->OwnedProgram)
        {
            Fail(FString::Printf(TEXT("program %s: %s"), *Program->GetName(), *UsdBrain::TakeNativeError(Error, TEXT("refused"))));
            return false;
        }
        const uint64 DriverSeed = bUseProgramSeed ? brain_program_seed(State->OwnedProgram) : NativeSeed;
        State->Driver = brain_rig_driver_create(State->Rig, State->OwnedProgram, &Host, DriverSeed, &Error);
        if (!State->Driver)
        {
            Fail(FString::Printf(TEXT("program %s: %s"), *Program->GetName(), *UsdBrain::TakeNativeError(Error, TEXT("refused"))));
            return false;
        }
        State->Brain = brain_rig_driver_brain(State->Driver);
        State->Program = State->OwnedProgram;
        State->RigBasis = FBasis(MakeConvention(RigAsset->UpAxis, RigAsset->MetersPerUnit));
        State->BrainBasis = FBasis(BrainVectorConvention(RigAsset->UpAxis == EBrainUpAxis::Z ? EUpAxis::Z : EUpAxis::Y));
        State->bUpIsZ = RigAsset->UpAxis == EBrainUpAxis::Z;
    }
    else
    {
        // A program pinned to no rig: the brain alone.
        State->OwnedProgram = brain_load(Program->ProgramBytes.GetData(), static_cast<size_t>(Program->ProgramBytes.Num()), &Error);
        if (!State->OwnedProgram)
        {
            Fail(FString::Printf(TEXT("program %s: %s"), *Program->GetName(), *UsdBrain::TakeNativeError(Error, TEXT("refused"))));
            return false;
        }
        if (!brain_rig_check_program(nullptr, State->OwnedProgram, &Error))
        {
            Fail(FString::Printf(TEXT("program %s needs its rig asset: %s"), *Program->GetName(),
                *UsdBrain::TakeNativeError(Error, TEXT("pinned to a rig"))));
            return false;
        }
        State->Program = State->OwnedProgram;
        const uint64 UseSeed = bUseProgramSeed ? brain_program_seed(State->Program) : NativeSeed;
        State->Brain = brain_create(State->Program, &Host, UseSeed, &Error);
        if (!State->Brain)
        {
            Fail(FString::Printf(TEXT("program %s: %s"), *Program->GetName(), *UsdBrain::TakeNativeError(Error, TEXT("refused"))));
            return false;
        }
        State->BrainBasis = FBasis(BrainVectorConvention(EUpAxis::Y));
    }

    const brain_program* NativeProgram = State->Program;
    State->Clock.Configure(brain_program_tick_rate(NativeProgram), static_cast<uint32>(FMath::Max(1, MaxStepsPerFrame)));
    const uint32 ChannelCount = brain_program_channel_count(NativeProgram);
    BuildIndex(State->ChannelIndex, ChannelCount, [NativeProgram](uint32 I) { return brain_program_channel_label(NativeProgram, I); });
    for (uint32 Channel = 0; Channel < ChannelCount; ++Channel)
    {
        State->ChannelTypes.Add(brain_program_channel_type(NativeProgram, Channel));
        State->ChannelIsOut.Add(brain_program_channel_is_out(NativeProgram, Channel) != 0);
    }
    BuildIndex(State->SourceIndex, brain_program_source_count(NativeProgram), [NativeProgram](uint32 I) { return brain_program_source_label(NativeProgram, I); });
    BuildIndex(State->SlotIndex, brain_program_slot_count(NativeProgram), [NativeProgram](uint32 I) { return brain_program_slot_label(NativeProgram, I); });
    BuildIndex(State->MachineIndex, brain_program_machine_count(NativeProgram), [NativeProgram](uint32 I) { return brain_program_machine_label(NativeProgram, I); });
    BuildIndex(State->StateIndex, brain_program_state_count(NativeProgram), [NativeProgram](uint32 I) { return brain_program_state_label(NativeProgram, I); });
    for (uint32 Output = 0, Count = brain_program_output_count(NativeProgram); Output < Count; ++Output)
    {
        State->OutputNames.Add(UsdBrain::LabelToName(brain_program_output_label(NativeProgram, Output)));
    }
    for (uint32 Sensor = 0, Count = brain_program_sensor_count(NativeProgram); Sensor < Count; ++Sensor)
    {
        FBrainSensorBinding& Binding = State->Sensors.AddDefaulted_GetRef();
        Binding.Kind = brain_program_sensor_kind(NativeProgram, Sensor);
        Binding.RangeMeters = brain_program_sensor_range(NativeProgram, Sensor);
        Binding.FovDegrees = brain_program_sensor_fov(NativeProgram, Sensor);
        Binding.OriginInput = brain_program_sensor_origin_input(NativeProgram, Sensor);
        Binding.ResultType = brain_program_sensor_result_type(NativeProgram, Sensor);
        for (uint32 Tag = 0, Tags = brain_program_sensor_filter_tag_count(NativeProgram, Sensor); Tag < Tags; ++Tag)
        {
            Binding.Tags.Add(UsdBrain::LabelToName(brain_program_sensor_filter_tag(NativeProgram, Sensor, Tag)));
        }
    }

    // Write-back channels must be Float3 In channels.
    const auto ResolveWriteBack = [this](FName Label) {
        const int32 Channel = FindChannel(Label);
        if (Label.IsNone())
        {
            return static_cast<int32>(INDEX_NONE);
        }
        if (Channel == INDEX_NONE || State->ChannelIsOut[Channel] || State->ChannelTypes[Channel] != BRAIN_FLOAT3)
        {
            UE_LOG(LogUsdBrain, Warning, TEXT("%s: write-back channel %s is not a Float3 In channel of %s"), *GetPathName(),
                *Label.ToString(), *Program->GetName());
            return static_cast<int32>(INDEX_NONE);
        }
        return Channel;
    };
    State->PositionChannel = ResolveWriteBack(PositionChannel);
    State->VelocityChannel = ResolveWriteBack(VelocityChannel);
    State->WriteBackSource = FMath::Max(0, ResolveSource(WriteBackSource));

    // The pose: joints in the native rig's order, bone names from the asset.
    JointBoneNames.Reset();
    if (State->Rig)
    {
        State->JointCount = brain_rig_joint_count(State->Rig);
        State->JointMatrices.assign(static_cast<size_t>(State->JointCount) * 16, 0.0);
        State->LastPose.assign(State->JointCount, XformIdentity());
        State->NewPose.assign(State->JointCount, XformIdentity());
        State->PoseHandoff.Configure(State->JointCount);
        const TArray<FName> AssetNames = RigAsset->GetJointBoneNames();
        for (uint32 Joint = 0; Joint < State->JointCount; ++Joint)
        {
            const FString Path = UTF8_TO_TCHAR(brain_rig_joint_path(State->Rig, Joint));
            const bool bAssetAgrees = static_cast<int32>(Joint) < RigAsset->Joints.Num() && RigAsset->Joints[Joint].Path == Path;
            if (bAssetAgrees)
            {
                JointBoneNames.Add(AssetNames[Joint]);
            }
            else if (const FName* Override = RigAsset->JointBoneOverrides.Find(Path))
            {
                JointBoneNames.Add(*Override);
            }
            else
            {
                JointBoneNames.Add(FName(*FPaths::GetCleanFilename(Path)));
            }
        }
        char* EvaluateError = nullptr;
        if (!brain_rig_driver_evaluate(State->Driver, &EvaluateError))
        {
            Fail(UsdBrain::TakeNativeError(EvaluateError, TEXT("the rig's first evaluation failed")));
            return false;
        }
        PublishPose();
    }
    ++JointNamesVersion;
    SetComponentTickEnabled(true);
    UE_LOG(LogUsdBrain, Log, TEXT("%s: started %s at %.1f Hz (%u joints)"), *GetPathName(), *Program->GetName(),
        State->Clock.GetTickRate(), State->JointCount);
    return true;
}

void UBrainComponent::StopBrain()
{
    if (bInsideStep)
    {
        bStopRequested = true;
        return;
    }
    FreeNative();
}

void UBrainComponent::FreeNative()
{
    if (!State)
    {
        return;
    }
    if (State->Driver)
    {
        brain_rig_driver_destroy(State->Driver);
    }
    else if (State->Brain)
    {
        brain_destroy(State->Brain);
    }
    brain_program_free(State->OwnedProgram);
    brain_rig_close(State->Rig);
    State.Reset();
}

bool UBrainComponent::IsRunning() const
{
    return State && State->Brain;
}

int64 UBrainComponent::GetTickCount() const
{
    return State && State->Brain ? static_cast<int64>(brain_tick_count(State->Brain)) : 0;
}

float UBrainComponent::GetInterpolationAlpha() const
{
    return State ? static_cast<float>(State->Clock.GetAlpha()) : 0.0f;
}

void UBrainComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (!State || !State->Brain)
    {
        return;
    }
    const uint32 Steps = State->Clock.Advance(DeltaTime);
    for (uint32 Step = 0; Step < Steps; ++Step)
    {
        if (!RunFixedStep())
        {
            return;
        }
    }
    ApplyRootMotion();
}

bool UBrainComponent::RunFixedStep()
{
    if (!State || !State->Brain || bInsideStep)
    {
        return false;
    }
    bResimulating = State->ResimulateUntilTick > brain_tick_count(State->Brain);

    // 1. Sample inputs.
    SampleEnhancedInput();
    PushWriteBackChannels();
    State->Inputs.Drain(&PushToBrain, State->Brain);

    // 2-3. Tick (callbacks arrive inside), rig, taps.
    State->Events.Reset();
    State->bCapsuleThisStep = false;
    bInsideStep = true;
    bool bOk = true;
    FString Error;
    if (State->Driver)
    {
        char* NativeError = nullptr;
        bOk = brain_rig_driver_step(State->Driver, &NativeError) == 1;
        if (!bOk)
        {
            Error = UsdBrain::TakeNativeError(NativeError, TEXT("the step failed"));
        }
    }
    else
    {
        brain_tick(State->Brain);
        bOk = brain_is_failed(State->Brain) == 0;
        if (!bOk)
        {
            Error = UTF8_TO_TCHAR(brain_last_error(State->Brain));
        }
    }
    bInsideStep = false;
    if (bStopRequested)
    {
        bStopRequested = false;
        FreeNative();
        return false;
    }
    if (!bOk)
    {
        Fail(Error);
        return false;
    }
    if (State->Driver)
    {
        const uint64 Failures = brain_rig_failure_count(State->Rig);
        if (Failures != State->ReportedRigFailures)
        {
            State->ReportedRigFailures = Failures;
            UE_LOG(LogUsdBrain, Warning, TEXT("%s: the rig refused a write: %s"), *GetPathName(),
                UTF8_TO_TCHAR(brain_rig_last_error(State->Rig)));
        }
    }
    State->bCapsuleActive = State->bCapsuleThisStep;

    // 4. Publish and dispatch.
    PublishPose();
    const int64 Tick = GetTickCount();
    if (State->bCapsuleThisStep && !(bResimulating && bSuppressCallbacksWhileResimulating))
    {
        const FVector Velocity = DirectionFromBrain(State->CapsuleVelocity) * 100.0;
        OnCapsuleVelocity.Broadcast(Velocity, State->CapsuleDeltaSeconds);
    }
    DispatchQueuedEvents();
    if (!State)
    {
        return false; // a handler stopped the brain
    }
    OnStepped.Broadcast(Tick);
    return State.IsValid();
}

void UBrainComponent::SampleEnhancedInput()
{
    UEnhancedInputComponent* Input = BoundInputComponent.Get();
    if (!Input)
    {
        return;
    }
    for (const FBrainInputBinding& Binding : BoundBindings)
    {
        if (Binding.Sampling != EBrainInputSampling::Held || !Binding.Action)
        {
            continue;
        }
        const int32 Channel = FindChannel(Binding.Channel);
        const int32 Source = ResolveSource(Binding.Source);
        if (Channel == INDEX_NONE || Source == INDEX_NONE)
        {
            continue;
        }
        const FInputActionValue Value = Input->GetBoundActionValue(Binding.Action);
        FBrainValue Sample;
        switch (State->ChannelTypes[Channel])
        {
        case BRAIN_BOOL:
            Sample = FBrainValue::MakeBool(Value.Get<bool>());
            break;
        case BRAIN_EVENT:
            if (!Value.Get<bool>())
            {
                continue;
            }
            Sample = FBrainValue::MakeEvent(true);
            break;
        case BRAIN_INT:
            Sample = FBrainValue::MakeInt(FMath::RoundToInt(Value.Get<float>() * Binding.Scale.X));
            break;
        case BRAIN_FLOAT:
            Sample = FBrainValue::MakeFloat(static_cast<float>(Value.Get<float>() * Binding.Scale.X));
            break;
        case BRAIN_FLOAT2:
            Sample = FBrainValue::MakeFloat2(Value.Get<FVector2D>() * FVector2D(Binding.Scale.X, Binding.Scale.Y));
            break;
        case BRAIN_FLOAT3:
            Sample = FBrainValue::MakeFloat3(Value.Get<FVector>() * Binding.Scale);
            break;
        default:
            continue;
        }
        PushInput(Channel, Sample, Source);
    }
}

void UBrainComponent::HandleEventAction(const FInputActionInstance& Instance)
{
    const UInputAction* Action = Instance.GetSourceAction();
    for (const FBrainInputBinding& Binding : BoundBindings)
    {
        if (Binding.Sampling != EBrainInputSampling::Event || Binding.Action != Action)
        {
            continue;
        }
        const int32 Channel = FindChannel(Binding.Channel);
        if (Channel == INDEX_NONE || !State)
        {
            continue;
        }
        const FBrainValue Value = State->ChannelTypes[Channel] == BRAIN_BOOL ? FBrainValue::MakeBool(true) : FBrainValue::MakeEvent(true);
        PushInput(Channel, Value, ResolveSource(Binding.Source));
    }
}

void UBrainComponent::BindEnhancedInput(UEnhancedInputComponent* InputComponent)
{
    if (!InputComponent || !InputMapping)
    {
        return;
    }
    BoundInputComponent = InputComponent;
    BoundBindings = InputMapping->Bindings;
    for (const FBrainInputBinding& Binding : BoundBindings)
    {
        if (!Binding.Action)
        {
            continue;
        }
        if (Binding.Sampling == EBrainInputSampling::Held)
        {
            InputComponent->BindActionValue(Binding.Action);
        }
        else
        {
            InputComponent->BindAction(Binding.Action, ETriggerEvent::Started, this, &UBrainComponent::HandleEventAction);
        }
    }
}

void UBrainComponent::PushWriteBackChannels()
{
    const AActor* Owner = GetOwner();
    if (!Owner)
    {
        return;
    }
    if (State->PositionChannel != INDEX_NONE)
    {
        PushInput(State->PositionChannel, FBrainValue::MakeFloat3(PositionToBrain(Owner->GetActorLocation())), State->WriteBackSource);
    }
    if (State->VelocityChannel != INDEX_NONE)
    {
        PushInput(State->VelocityChannel, FBrainValue::MakeFloat3(DirectionToBrain(Owner->GetVelocity()) / 100.0),
            State->WriteBackSource);
    }
}

void UBrainComponent::PublishPose()
{
    if (!State || !State->Rig || State->JointCount == 0)
    {
        return;
    }
    brain_rig_joint_pose_matrices_d(State->Rig, State->JointMatrices.data(), State->JointCount);
    State->RigBasis.JointsToUnreal(State->JointMatrices.data(), State->JointCount, State->NewPose.data());
    FPoseFrame& Frame = State->PoseHandoff.BeginWrite();
    Frame.Previous = State->bHavePose ? State->LastPose : State->NewPose;
    Frame.Current = State->NewPose;
    Frame.Step = ++State->PublishSequence;
    State->PoseHandoff.Publish();
    State->LastPose.swap(State->NewPose);
    State->bHavePose = true;
}

bool UBrainComponent::CopyPoseForAnimation(TArray<FTransform>& OutPrevious, TArray<FTransform>& OutCurrent, float& OutAlpha,
    uint64& OutStep)
{
    check(IsInGameThread());
    if (!State)
    {
        return false;
    }
    const FPoseFrame* Frame = State->PoseHandoff.AcquireLatest();
    if (!Frame)
    {
        return false;
    }
    const int32 Count = static_cast<int32>(Frame->Current.size());
    OutPrevious.SetNum(Count, EAllowShrinking::No);
    OutCurrent.SetNum(Count, EAllowShrinking::No);
    for (int32 Joint = 0; Joint < Count; ++Joint)
    {
        OutPrevious[Joint] = ToTransform(Frame->Previous[Joint]);
        OutCurrent[Joint] = ToTransform(Frame->Current[Joint]);
    }
    OutAlpha = static_cast<float>(State->Clock.GetAlpha());
    OutStep = Frame->Step;
    return true;
}

void UBrainComponent::DispatchQueuedEvents()
{
    if (!State || State->Events.Num() == 0)
    {
        return;
    }
    // Handlers may push, stop the brain or restore: work on a copy.
    TArray<FBrainQueuedEvent> Events = MoveTemp(State->Events);
    State->Events.Reset();
    const int64 Tick = GetTickCount();
    const TArray<FName> OutputNames = State->OutputNames;
    for (const FBrainQueuedEvent& Queued : Events)
    {
        FBrainEvent Event;
        Event.Output = static_cast<int32>(Queued.Output);
        Event.Name = OutputNames.IsValidIndex(Event.Output) ? OutputNames[Event.Output] : NAME_None;
        Event.Phase = Queued.Phase <= BRAIN_PHASE_CLOSE ? static_cast<EBrainEventPhase>(Queued.Phase) : EBrainEventPhase::Fire;
        Event.Tick = Tick;
        for (const brain_value& Value : Queued.Payload)
        {
            Event.Payload.Add(UsdBrain::FromNative(Value));
        }
        OnBrainEvent.Broadcast(Event);
        if (const FGameplayTag* Tag = EventTags.Find(Event.Name))
        {
            OnBrainGameplayEvent.Broadcast(*Tag, Event);
            if (bSendGameplayEvents && GetOwner())
            {
                FGameplayEventData Data;
                Data.EventTag = *Tag;
                Data.Instigator = GetOwner();
                Data.Target = GetOwner();
                for (const FBrainValue& Value : Event.Payload)
                {
                    if (Value.Type == EBrainValueType::Float)
                    {
                        Data.EventMagnitude = Value.Float;
                        break;
                    }
                }
                UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(GetOwner(), *Tag, Data);
            }
        }
    }
}

void UBrainComponent::ApplyRootMotion()
{
    if (!State || !State->bCapsuleActive || RootMotionMode == EBrainRootMotionMode::None)
    {
        return;
    }
    APawn* Pawn = Cast<APawn>(GetOwner());
    UPawnMovementComponent* Movement = Pawn ? Pawn->GetMovementComponent() : nullptr;
    if (!Movement)
    {
        return;
    }
    const FVector WorldVelocity = DirectionFromBrain(State->CapsuleVelocity) * 100.0;
    if (RootMotionMode == EBrainRootMotionMode::RequestDirectMove)
    {
        Movement->RequestDirectMove(WorldVelocity, false);
        return;
    }
    const double Speed = WorldVelocity.Size();
    if (Speed > UE_KINDA_SMALL_NUMBER)
    {
        const double MaxSpeed = Movement->GetMaxSpeed();
        const float Scale = MaxSpeed > 0.0 ? static_cast<float>(FMath::Min(Speed / MaxSpeed, 1.0)) : 1.0f;
        Pawn->AddMovementInput(WorldVelocity / Speed, Scale);
    }
}

void UBrainComponent::Fail(const FString& Reason)
{
    UE_LOG(LogUsdBrain, Error, TEXT("%s: %s"), *GetPathName(), *Reason);
    FreeNative();
    OnFailed.Broadcast(Reason);
}

USceneComponent* UBrainComponent::GetCharacterSpaceComponent() const
{
    AActor* Owner = GetOwner();
    if (!Owner)
    {
        return nullptr;
    }
    if (const ACharacter* Character = Cast<ACharacter>(Owner))
    {
        if (Character->GetMesh())
        {
            return Character->GetMesh();
        }
    }
    if (USkeletalMeshComponent* Mesh = Owner->FindComponentByClass<USkeletalMeshComponent>())
    {
        return Mesh;
    }
    return Owner->GetRootComponent();
}

int32 UBrainComponent::FindChannel(FName Label) const
{
    return State ? LookUp(State->ChannelIndex, State->ChannelCache, Label) : INDEX_NONE;
}

int32 UBrainComponent::FindSource(FName Label) const
{
    return State ? LookUp(State->SourceIndex, State->SourceCache, Label) : INDEX_NONE;
}

int32 UBrainComponent::FindSlot(FName Label) const
{
    return State ? LookUp(State->SlotIndex, State->SlotCache, Label) : INDEX_NONE;
}

int32 UBrainComponent::FindMachine(FName Label) const
{
    return State ? LookUp(State->MachineIndex, State->MachineCache, Label) : INDEX_NONE;
}

int32 UBrainComponent::FindState(FName Label) const
{
    return State ? LookUp(State->StateIndex, State->StateCache, Label) : INDEX_NONE;
}

int32 UBrainComponent::FindRigInput(const FString& Path) const
{
    if (!State || !State->Rig)
    {
        return INDEX_NONE;
    }
    const uint32 Input = brain_rig_find_host_input(State->Rig, TCHAR_TO_UTF8(*Path));
    return Input == BRAIN_NONE ? INDEX_NONE : static_cast<int32>(Input);
}

int32 UBrainComponent::ResolveSource(FName Source) const
{
    return Source.IsNone() ? 0 : FindSource(Source);
}

bool UBrainComponent::ValidateInput(int32 Channel, const FBrainValue& Value, int32 Source) const
{
    if (!State || !State->ChannelTypes.IsValidIndex(Channel) || State->ChannelIsOut[Channel])
    {
        return false;
    }
    if (Source < 0 || Source >= static_cast<int32>(State->SourceIndex.Num()))
    {
        return false;
    }
    return static_cast<uint8>(Value.Type) == State->ChannelTypes[Channel];
}

bool UBrainComponent::PushInput(int32 Channel, const FBrainValue& Value, int32 Source)
{
    if (!ValidateInput(Channel, Value, Source))
    {
        return false;
    }
    State->Inputs.QueueOnce(static_cast<uint32>(Channel), static_cast<uint32>(Source), UsdBrain::ToNative(Value));
    return true;
}

bool UBrainComponent::PushInput(int32 Channel, bool bValue, int32 Source)
{
    const bool bEvent = State && State->ChannelTypes.IsValidIndex(Channel) && State->ChannelTypes[Channel] == BRAIN_EVENT;
    return PushInput(Channel, bEvent ? FBrainValue::MakeEvent(bValue) : FBrainValue::MakeBool(bValue), Source);
}

bool UBrainComponent::PushInput(int32 Channel, int32 Value, int32 Source)
{
    return PushInput(Channel, FBrainValue::MakeInt(Value), Source);
}

bool UBrainComponent::PushInput(int32 Channel, float Value, int32 Source)
{
    return PushInput(Channel, FBrainValue::MakeFloat(Value), Source);
}

bool UBrainComponent::PushInput(int32 Channel, const FVector2D& Value, int32 Source)
{
    return PushInput(Channel, FBrainValue::MakeFloat2(Value), Source);
}

bool UBrainComponent::PushInput(int32 Channel, const FVector& Value, int32 Source)
{
    return PushInput(Channel, FBrainValue::MakeFloat3(Value), Source);
}

bool UBrainComponent::PushInput(int32 Channel, const FQuat& Value, int32 Source)
{
    return PushInput(Channel, FBrainValue::MakeQuat(Value), Source);
}

bool UBrainComponent::SetHeldInput(int32 Channel, const FBrainValue& Value, int32 Source)
{
    if (!ValidateInput(Channel, Value, Source))
    {
        return false;
    }
    State->Inputs.SetHeld(static_cast<uint32>(Channel), static_cast<uint32>(Source), UsdBrain::ToNative(Value));
    return true;
}

bool UBrainComponent::ClearHeldInput(int32 Channel, int32 Source)
{
    return State && Channel >= 0 && Source >= 0 &&
           State->Inputs.ClearHeld(static_cast<uint32>(Channel), static_cast<uint32>(Source));
}

bool UBrainComponent::PushInputByIndex(int32 Channel, const FBrainValue& Value, int32 Source)
{
    return PushInput(Channel, Value, Source);
}

bool UBrainComponent::PushInputByName(FName Channel, const FBrainValue& Value, FName Source)
{
    return PushInput(FindChannel(Channel), Value, ResolveSource(Source));
}

bool UBrainComponent::PushBool(FName Channel, bool bValue, FName Source)
{
    return PushInput(FindChannel(Channel), bValue, ResolveSource(Source));
}

bool UBrainComponent::PushFloat(FName Channel, float Value, FName Source)
{
    return PushInput(FindChannel(Channel), Value, ResolveSource(Source));
}

bool UBrainComponent::PushVector2D(FName Channel, FVector2D Value, FName Source)
{
    return PushInput(FindChannel(Channel), Value, ResolveSource(Source));
}

bool UBrainComponent::PushVector(FName Channel, FVector Value, FName Source)
{
    return PushInput(FindChannel(Channel), Value, ResolveSource(Source));
}

bool UBrainComponent::TriggerEvent(FName Channel, FName Source)
{
    return PushInput(FindChannel(Channel), FBrainValue::MakeEvent(true), ResolveSource(Source));
}

bool UBrainComponent::SetHeldInputByName(FName Channel, const FBrainValue& Value, FName Source)
{
    return SetHeldInput(FindChannel(Channel), Value, ResolveSource(Source));
}

bool UBrainComponent::ClearHeldInputByName(FName Channel, FName Source)
{
    return ClearHeldInput(FindChannel(Channel), ResolveSource(Source));
}

bool UBrainComponent::SetSourceEnabled(FName Source, bool bEnabled)
{
    const int32 Index = ResolveSource(Source);
    return State && State->Brain && Index != INDEX_NONE && !bInsideStep &&
           brain_set_source_enabled(State->Brain, static_cast<uint32>(Index), bEnabled ? 1 : 0) == 1;
}

bool UBrainComponent::IsSourceEnabled(FName Source) const
{
    const int32 Index = ResolveSource(Source);
    return State && State->Brain && Index != INDEX_NONE &&
           brain_get_source_enabled(State->Brain, static_cast<uint32>(Index)) == 1;
}

bool UBrainComponent::PushDrag(int32 RigInput, const FBrainValue& Value, bool bHeld)
{
    if (!State || !State->Brain || RigInput < 0 || bInsideStep)
    {
        return false;
    }
    if (!bHeld)
    {
        return brain_push_drag(State->Brain, static_cast<uint32>(RigInput), nullptr, 0) == 1;
    }
    const brain_value Native = UsdBrain::ToNative(Value);
    return brain_push_drag(State->Brain, static_cast<uint32>(RigInput), &Native, 1) == 1;
}

bool UBrainComponent::GetOutChannel(FName Channel, FBrainValue& OutValue) const
{
    const int32 Index = FindChannel(Channel);
    brain_value Native;
    if (Index == INDEX_NONE || !State->Brain || !brain_get_out_channel(State->Brain, static_cast<uint32>(Index), &Native))
    {
        return false;
    }
    OutValue = UsdBrain::FromNative(Native);
    return true;
}

bool UBrainComponent::GetSlotValue(FName Slot, FBrainValue& OutValue) const
{
    const int32 Index = FindSlot(Slot);
    brain_value Native;
    if (Index == INDEX_NONE || !State->Brain || !brain_get_slot(State->Brain, static_cast<uint32>(Index), &Native))
    {
        return false;
    }
    OutValue = UsdBrain::FromNative(Native);
    return true;
}

FName UBrainComponent::GetActiveState(FName Machine) const
{
    const int32 Index = FindMachine(Machine);
    if (Index == INDEX_NONE || !State->Brain)
    {
        return NAME_None;
    }
    const uint32 Active = brain_get_active_state(State->Brain, static_cast<uint32>(Index));
    return Active == BRAIN_NONE ? NAME_None : UsdBrain::LabelToName(brain_program_state_label(State->Program, Active));
}

bool UBrainComponent::IsInState(FName Machine, FName StateName) const
{
    const int32 MachineIndex = FindMachine(Machine);
    const int32 StateIndex = FindState(StateName);
    return MachineIndex != INDEX_NONE && StateIndex != INDEX_NONE && State->Brain &&
           brain_get_active_state(State->Brain, static_cast<uint32>(MachineIndex)) == static_cast<uint32>(StateIndex);
}

FVector UBrainComponent::DirectionToBrain(const FVector& WorldDirection) const
{
    const USceneComponent* Space = GetCharacterSpaceComponent();
    const FVector Local = Space ? Space->GetComponentTransform().InverseTransformVectorNoScale(WorldDirection) : WorldDirection;
    const double In[3] = {Local.X, Local.Y, Local.Z};
    double Out[3];
    const FBasis Basis = State ? State->BrainBasis : FBasis(BrainVectorConvention(EUpAxis::Y));
    Basis.DirectionFromUnreal(In, Out);
    return FVector(Out[0], Out[1], Out[2]);
}

FVector UBrainComponent::DirectionFromBrain(const FVector& BrainDirection) const
{
    const double In[3] = {BrainDirection.X, BrainDirection.Y, BrainDirection.Z};
    double Out[3];
    const FBasis Basis = State ? State->BrainBasis : FBasis(BrainVectorConvention(EUpAxis::Y));
    Basis.DirectionToUnreal(In, Out);
    const FVector Local(Out[0], Out[1], Out[2]);
    const USceneComponent* Space = GetCharacterSpaceComponent();
    return Space ? Space->GetComponentTransform().TransformVectorNoScale(Local) : Local;
}

FVector UBrainComponent::PositionToBrain(const FVector& WorldPosition) const
{
    const double In[3] = {WorldPosition.X, WorldPosition.Y, WorldPosition.Z};
    double Out[3];
    const FBasis Basis = State ? State->BrainBasis : FBasis(BrainVectorConvention(EUpAxis::Y));
    Basis.PointFromUnreal(In, Out);
    return FVector(Out[0], Out[1], Out[2]);
}

bool UBrainComponent::SaveSnapshot(TArray<uint8>& OutBytes) const
{
    OutBytes.Reset();
    if (!State || !State->Brain || bInsideStep)
    {
        return false;
    }
    // The size varies from tick to tick: ask, allocate, write.
    const size_t Size = brain_snapshot(State->Brain, nullptr, 0);
    if (Size == 0 || Size > static_cast<size_t>(MAX_int32))
    {
        return false;
    }
    OutBytes.SetNumUninitialized(static_cast<int32>(Size));
    if (brain_snapshot(State->Brain, OutBytes.GetData(), Size) != Size)
    {
        OutBytes.Reset();
        return false;
    }
    return true;
}

bool UBrainComponent::RestoreSnapshot(const TArray<uint8>& Bytes)
{
    if (!State || !State->Brain || bInsideStep)
    {
        return false;
    }
    const uint64 Before = brain_tick_count(State->Brain);
    if (!brain_restore(State->Brain, Bytes.GetData(), static_cast<size_t>(Bytes.Num())))
    {
        return false;
    }
    State->Inputs.ClearQueued();
    if (State->Driver)
    {
        brain_rig_apply_pending_resets(State->Rig, State->Brain);
    }
    State->ResimulateUntilTick = FMath::Max(State->ResimulateUntilTick, Before);
    State->bHavePose = false;
    State->bCapsuleActive = false;
    return true;
}

int32 UBrainComponent::AdvanceFixedSteps(int32 Count)
{
    int32 Ran = 0;
    for (; Ran < Count; ++Ran)
    {
        if (!RunFixedStep())
        {
            break;
        }
    }
    return Ran;
}

void UBrainComponent::GetDebugLines(TArray<FString>& OutLines) const
{
    if (!State || !State->Brain)
    {
        OutLines.Add(FString::Printf(TEXT("%s: not running"), *GetNameSafe(GetOwner())));
        return;
    }
    const brain_program* NativeProgram = State->Program;
    OutLines.Add(FString::Printf(TEXT("%s  %s  tick %llu  %.1f Hz  alpha %.2f  dropped %llu%s"),
        *GetNameSafe(GetOwner()), *GetNameSafe(Program), static_cast<unsigned long long>(brain_tick_count(State->Brain)),
        State->Clock.GetTickRate(), State->Clock.GetAlpha(), static_cast<unsigned long long>(State->Clock.GetStepsDropped()),
        brain_is_failed(State->Brain) ? TEXT("  FAILED") : TEXT("")));
    for (uint32 Machine = 0, Count = brain_program_machine_count(NativeProgram); Machine < Count; ++Machine)
    {
        const uint32 Active = brain_get_active_state(State->Brain, Machine);
        OutLines.Add(FString::Printf(TEXT("  machine %s: %s"), UTF8_TO_TCHAR(brain_program_machine_label(NativeProgram, Machine)),
            Active == BRAIN_NONE ? TEXT("-") : UTF8_TO_TCHAR(brain_program_state_label(NativeProgram, Active))));
    }
    for (uint32 Channel = 0, Count = brain_program_channel_count(NativeProgram); Channel < Count; ++Channel)
    {
        brain_value Value;
        if (brain_program_channel_is_out(NativeProgram, Channel) && brain_get_out_channel(State->Brain, Channel, &Value))
        {
            OutLines.Add(FString::Printf(TEXT("  out %s = %s"), UTF8_TO_TCHAR(brain_program_channel_label(NativeProgram, Channel)),
                *UsdBrain::FromNative(Value).ToString()));
        }
    }
    for (uint32 Slot = 0, Count = brain_program_slot_count(NativeProgram); Slot < Count; ++Slot)
    {
        brain_value Value;
        if (brain_get_slot(State->Brain, Slot, &Value))
        {
            OutLines.Add(FString::Printf(TEXT("  slot %s = %s"), UTF8_TO_TCHAR(brain_program_slot_label(NativeProgram, Slot)),
                *UsdBrain::FromNative(Value).ToString()));
        }
    }
    OutLines.Add(FString::Printf(TEXT("  held inputs %u, queued %u, joints %u"), State->Inputs.NumHeld(), State->Inputs.NumQueued(),
        State->JointCount));
}
