#include "BrainProgramAsset.h"

#include "BrainValueConversion.h"
#include "EditorFramework/AssetImportData.h"
#include "RigProgramAsset.h"
#include "UsdBrainRuntimeModule.h"

#include "brain_rig_c.h"

namespace
{
/** Loads Bytes; null with OutError on refusal. */
brain_program* LoadProgram(const TArray<uint8>& Bytes, FString& OutError)
{
    if (!FUsdBrainRuntimeModule::IsNativeLibraryLoaded())
    {
        OutError = FUsdBrainRuntimeModule::GetNativeLibraryError();
        return nullptr;
    }
    char* Error = nullptr;
    brain_program* Program = brain_load(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), &Error);
    if (!Program)
    {
        OutError = UsdBrain::TakeNativeError(Error, TEXT("the .brainexec was refused"));
    }
    return Program;
}

/** brain_rig_check_program against the rig asset's bytes (null rig: no rig). */
bool CheckProgramAgainst(const brain_program* Program, const URigProgramAsset* Rig, FString& OutError)
{
    brain_rig* NativeRig = nullptr;
    char* Error = nullptr;
    if (Rig)
    {
        NativeRig = brain_rig_open(Rig->RigBytes.GetData(), static_cast<size_t>(Rig->RigBytes.Num()), &Error);
        if (!NativeRig)
        {
            OutError = FString::Printf(TEXT("the rig asset %s cannot be opened: %s"), *Rig->GetName(),
                *UsdBrain::TakeNativeError(Error, TEXT("refused")));
            return false;
        }
    }
    const bool bOk = brain_rig_check_program(NativeRig, Program, &Error) == 1;
    if (!bOk)
    {
        OutError = UsdBrain::TakeNativeError(Error, TEXT("the program does not fit the rig"));
    }
    brain_rig_close(NativeRig);
    return bOk;
}
} // namespace

bool UBrainProgramAsset::SetProgramBytes(const TArray<uint8>& Bytes, URigProgramAsset* InRig, FString& OutError)
{
    brain_program* Program = LoadProgram(Bytes, OutError);
    if (!Program)
    {
        return false;
    }
    if (!CheckProgramAgainst(Program, InRig, OutError))
    {
        brain_program_free(Program);
        return false;
    }

    ProgramBytes = Bytes;
    Rig = InRig;
    TickRate = brain_program_tick_rate(Program);
    AuthoredSeed = URigProgramAsset::FormatHash(brain_program_seed(Program));
    RigHash = URigProgramAsset::FormatHash(brain_program_rig_hash(Program));
    RigexecFormat = static_cast<int32>(brain_program_rigexec_format(Program));
    RegistryAbi = static_cast<int32>(brain_program_registry_abi(Program));

    Channels.Reset();
    for (uint32 Index = 0, Count = brain_program_channel_count(Program); Index < Count; ++Index)
    {
        FBrainChannelInfo& Info = Channels.AddDefaulted_GetRef();
        Info.Label = UsdBrain::LabelToName(brain_program_channel_label(Program, Index));
        Info.Type = UsdBrain::ToValueType(brain_program_channel_type(Program, Index));
        Info.bOut = brain_program_channel_is_out(Program, Index) != 0;
    }
    Sources.Reset();
    for (uint32 Index = 0, Count = brain_program_source_count(Program); Index < Count; ++Index)
    {
        Sources.Add(UsdBrain::LabelToName(brain_program_source_label(Program, Index)));
    }
    Slots.Reset();
    for (uint32 Index = 0, Count = brain_program_slot_count(Program); Index < Count; ++Index)
    {
        FBrainSlotInfo& Info = Slots.AddDefaulted_GetRef();
        Info.Label = UsdBrain::LabelToName(brain_program_slot_label(Program, Index));
        Info.Type = UsdBrain::ToValueType(brain_program_slot_type(Program, Index));
    }
    Taps.Reset();
    for (uint32 Index = 0, Count = brain_program_tap_count(Program); Index < Count; ++Index)
    {
        FBrainTapInfo& Info = Taps.AddDefaulted_GetRef();
        Info.Label = UsdBrain::LabelToName(brain_program_tap_label(Program, Index));
        Info.RigOpOutput = static_cast<int32>(brain_program_tap_rig_output(Program, Index));
        Info.Type = UsdBrain::ToValueType(brain_program_tap_type(Program, Index));
    }
    Outputs.Reset();
    for (uint32 Index = 0, Count = brain_program_output_count(Program); Index < Count; ++Index)
    {
        FBrainOutputInfo& Info = Outputs.AddDefaulted_GetRef();
        Info.Label = UsdBrain::LabelToName(brain_program_output_label(Program, Index));
        const uint8 Kind = brain_program_output_kind(Program, Index);
        Info.Kind = Kind <= BRAIN_OUTPUT_LOCOMOTION ? static_cast<EBrainOutputKind>(Kind) : EBrainOutputKind::Invalid;
    }
    Sensors.Reset();
    for (uint32 Index = 0, Count = brain_program_sensor_count(Program); Index < Count; ++Index)
    {
        FBrainSensorInfo& Info = Sensors.AddDefaulted_GetRef();
        Info.Label = UsdBrain::LabelToName(brain_program_sensor_label(Program, Index));
        const uint8 Kind = brain_program_sensor_kind(Program, Index);
        Info.Kind = Kind <= 4 ? static_cast<EBrainSensorKind>(Kind) : EBrainSensorKind::Invalid;
        Info.Range = brain_program_sensor_range(Program, Index);
        Info.Fov = brain_program_sensor_fov(Program, Index);
        const uint32 Origin = brain_program_sensor_origin_input(Program, Index);
        Info.OriginInput = Origin == BRAIN_NONE ? INDEX_NONE : static_cast<int32>(Origin);
        Info.ResultType = UsdBrain::ToValueType(brain_program_sensor_result_type(Program, Index));
        Info.PeriodTicks = static_cast<int32>(brain_program_sensor_period_ticks(Program, Index));
        for (uint32 Tag = 0, Tags = brain_program_sensor_filter_tag_count(Program, Index); Tag < Tags; ++Tag)
        {
            Info.FilterTags.Add(UsdBrain::LabelToName(brain_program_sensor_filter_tag(Program, Index, Tag)));
        }
    }
    Machines.Reset();
    for (uint32 Index = 0, Count = brain_program_machine_count(Program); Index < Count; ++Index)
    {
        Machines.Add(UsdBrain::LabelToName(brain_program_machine_label(Program, Index)));
    }
    States.Reset();
    for (uint32 Index = 0, Count = brain_program_state_count(Program); Index < Count; ++Index)
    {
        States.Add(UsdBrain::LabelToName(brain_program_state_label(Program, Index)));
    }
    brain_program_free(Program);
    return true;
}

bool UBrainProgramAsset::CheckAgainstRig(FString& OutError) const
{
    brain_program* Program = LoadProgram(ProgramBytes, OutError);
    if (!Program)
    {
        return false;
    }
    const bool bOk = CheckProgramAgainst(Program, Rig, OutError);
    brain_program_free(Program);
    return bOk;
}

uint64 UBrainProgramAsset::ReadRigHash(const TArray<uint8>& Bytes, FString* OutError)
{
    FString Error;
    brain_program* Program = LoadProgram(Bytes, Error);
    if (!Program)
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return 0;
    }
    const uint64 Hash = brain_program_rig_hash(Program);
    brain_program_free(Program);
    return Hash;
}

void UBrainProgramAsset::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
    if (!HasAnyFlags(RF_ClassDefaultObject))
    {
        AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
    }
#endif
    Super::PostInitProperties();
}
