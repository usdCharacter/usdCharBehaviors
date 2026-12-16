#include "RigProgramAsset.h"

#include "BrainValueConversion.h"
#include "EditorFramework/AssetImportData.h"
#include "UsdBrainRuntimeModule.h"

#include "brain_rig_c.h"

bool URigProgramAsset::SetRigBytes(const TArray<uint8>& Bytes, FString& OutError)
{
    if (!FUsdBrainRuntimeModule::IsNativeLibraryLoaded())
    {
        OutError = FUsdBrainRuntimeModule::GetNativeLibraryError();
        return false;
    }
    char* Error = nullptr;
    brain_rig* Rig = brain_rig_open(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), &Error);
    if (!Rig)
    {
        OutError = UsdBrain::TakeNativeError(Error, TEXT("the .rigexec was refused"));
        return false;
    }

    RigBytes = Bytes;
    TableHash = FormatHash(brain_rig_table_hash(Rig));
    RigexecFormat = static_cast<int32>(brain_rig_rigexec_format());
    RegistryAbi = static_cast<int32>(brain_rig_registry_abi());

    HostInputs.Reset();
    const uint32 InputCount = brain_rig_host_input_count(Rig);
    for (uint32 Input = 0; Input < InputCount; ++Input)
    {
        FRigHostInputInfo& Info = HostInputs.AddDefaulted_GetRef();
        Info.Name = UTF8_TO_TCHAR(brain_rig_host_input_name(Rig, Input));
        Info.Kind = brain_rig_host_input_kind(Rig, Input);
    }
    OpOutputs.Reset();
    const uint32 OutputCount = brain_rig_op_output_count(Rig);
    for (uint32 Output = 0; Output < OutputCount; ++Output)
    {
        OpOutputs.Add(UTF8_TO_TCHAR(brain_rig_op_output_name(Rig, Output)));
    }
    Joints.Reset();
    const uint32 JointCount = brain_rig_joint_count(Rig);
    for (uint32 Joint = 0; Joint < JointCount; ++Joint)
    {
        FRigJointInfo& Info = Joints.AddDefaulted_GetRef();
        Info.Path = UTF8_TO_TCHAR(brain_rig_joint_path(Rig, Joint));
        const uint32 Parent = brain_rig_joint_parent(Rig, Joint);
        Info.Parent = Parent == BRAIN_NONE ? INDEX_NONE : static_cast<int32>(Parent);
    }
    brain_rig_close(Rig);
    return true;
}

uint64 URigProgramAsset::GetTableHash() const
{
    return TableHash.IsEmpty() ? 0 : FCString::Strtoui64(*TableHash, nullptr, 16);
}

TArray<FName> URigProgramAsset::GetJointBoneNames() const
{
    TArray<FName> Names;
    Names.Reserve(Joints.Num());
    for (const FRigJointInfo& Joint : Joints)
    {
        if (const FName* Override = JointBoneOverrides.Find(Joint.Path))
        {
            Names.Add(*Override);
            continue;
        }
        FString Leaf = Joint.Path;
        int32 Slash = INDEX_NONE;
        if (Leaf.FindLastChar(TEXT('/'), Slash))
        {
            Leaf.RightChopInline(Slash + 1);
        }
        Names.Add(FName(*Leaf));
    }
    return Names;
}

FString URigProgramAsset::FormatHash(uint64 Hash)
{
    return FString::Printf(TEXT("%016llx"), static_cast<unsigned long long>(Hash));
}

void URigProgramAsset::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
    if (!HasAnyFlags(RF_ClassDefaultObject))
    {
        AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
    }
#endif
    Super::PostInitProperties();
}
