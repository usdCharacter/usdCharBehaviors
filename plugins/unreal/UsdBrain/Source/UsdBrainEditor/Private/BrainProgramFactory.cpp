#include "BrainProgramFactory.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BrainProgramAsset.h"
#include "Editor.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/FeedbackContext.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RigProgramAsset.h"
#include "Subsystems/ImportSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "UsdBrainRuntimeModule.h"

#define LOCTEXT_NAMESPACE "UsdBrainEditor"

namespace
{
/**
 * The rig asset Bytes (a .brainexec) is pinned to. OutRig is null for a
 * program pinned to no rig. Prefers Preferred, then rigs in Folder, then
 * any rig in the project with the hash. False with OutError when there is
 * none or the program cannot be read.
 */
bool FindRigFor(const TArray<uint8>& Bytes, URigProgramAsset* Preferred, const FString& Folder, URigProgramAsset*& OutRig,
    FString& OutError)
{
    OutRig = nullptr;
    FString ReadError;
    const uint64 Hash = UBrainProgramAsset::ReadRigHash(Bytes, &ReadError);
    if (!ReadError.IsEmpty())
    {
        OutError = ReadError;
        return false;
    }
    if (Hash == 0)
    {
        return true;
    }
    if (Preferred && Preferred->GetTableHash() == Hash)
    {
        OutRig = Preferred;
        return true;
    }
    const FString Want = URigProgramAsset::FormatHash(Hash);
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByClass(URigProgramAsset::StaticClass()->GetClassPathName(), Assets);
    const FAssetData* Best = nullptr;
    for (const FAssetData& Data : Assets)
    {
        FString TagValue;
        if (!Data.GetTagValue(GET_MEMBER_NAME_CHECKED(URigProgramAsset, TableHash), TagValue) || TagValue != Want)
        {
            continue;
        }
        if (!Best || Data.PackagePath.ToString() == Folder)
        {
            Best = &Data;
        }
    }
    if (!Best)
    {
        OutError = FString::Printf(
            TEXT("this brain was compiled against a rig with table hash %s, and no imported rig asset has it. "
                 "Import the .rigexec it was compiled against first, or recompile the brain against your rig."),
            *Want);
        return false;
    }
    OutRig = Cast<URigProgramAsset>(Best->GetAsset());
    if (!OutRig)
    {
        OutError = FString::Printf(TEXT("cannot load the rig asset %s"), *Best->GetObjectPathString());
        return false;
    }
    return true;
}

FString FolderOf(const UObject* Parent)
{
    return Parent ? FPackageName::GetLongPackagePath(Parent->GetOutermost()->GetName()) : FString();
}
} // namespace

UBrainProgramFactory::UBrainProgramFactory()
{
    SupportedClass = UBrainProgramAsset::StaticClass();
    bCreateNew = false;
    bEditorImport = true;
    bText = false;
    Formats.Add(TEXT("brainexec;usdBrain compiled brain"));
}

UObject* UBrainProgramFactory::FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
    UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn)
{
    UImportSubsystem* ImportSubsystem = GEditor ? GEditor->GetEditorSubsystem<UImportSubsystem>() : nullptr;
    if (ImportSubsystem)
    {
        ImportSubsystem->BroadcastAssetPreImport(this, InClass, InParent, InName, Type);
    }
    const TArray<uint8> Bytes(Buffer, static_cast<int32>(BufferEnd - Buffer));
    FString Error;
    URigProgramAsset* Rig = nullptr;
    UBrainProgramAsset* Asset = nullptr;
    if (FindRigFor(Bytes, Cast<URigProgramAsset>(Context), FolderOf(InParent), Rig, Error))
    {
        // Validate on a transient object first, so a refused file leaves
        // nothing behind in the destination package.
        UBrainProgramAsset* Probe = NewObject<UBrainProgramAsset>(GetTransientPackage());
        if (Probe->SetProgramBytes(Bytes, Rig, Error))
        {
            Asset = NewObject<UBrainProgramAsset>(InParent, InClass, InName, Flags);
            Asset->SetProgramBytes(Bytes, Rig, Error);
            Asset->AssetImportData->Update(GetCurrentFilename());
        }
    }
    if (!Asset && Warn)
    {
        Warn->Logf(ELogVerbosity::Error, TEXT("usdBrain: cannot import %s: %s"), *GetCurrentFilename(), *Error);
    }
    if (ImportSubsystem)
    {
        ImportSubsystem->BroadcastAssetPostImport(this, Asset);
    }
    return Asset;
}

bool UBrainProgramFactory::CanReimport(UObject* Obj, TArray<FString>& OutFilenames)
{
    const UBrainProgramAsset* Asset = Cast<UBrainProgramAsset>(Obj);
    if (!Asset || !Asset->AssetImportData)
    {
        return false;
    }
    Asset->AssetImportData->ExtractFilenames(OutFilenames);
    return true;
}

void UBrainProgramFactory::SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths)
{
    UBrainProgramAsset* Asset = Cast<UBrainProgramAsset>(Obj);
    if (Asset && Asset->AssetImportData && NewReimportPaths.Num() == 1)
    {
        Asset->AssetImportData->UpdateFilenameOnly(NewReimportPaths[0]);
    }
}

EReimportResult::Type UBrainProgramFactory::Reimport(UObject* Obj)
{
    UBrainProgramAsset* Asset = Cast<UBrainProgramAsset>(Obj);
    if (!Asset || !Asset->AssetImportData)
    {
        return EReimportResult::Failed;
    }
    const FString Filename = Asset->AssetImportData->GetFirstFilename();
    TArray<uint8> Bytes;
    if (Filename.IsEmpty() || !FFileHelper::LoadFileToArray(Bytes, *Filename))
    {
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: cannot read %s for reimport"), *Filename);
        return EReimportResult::Failed;
    }
    FString Error;
    URigProgramAsset* Rig = nullptr;
    if (!FindRigFor(Bytes, Asset->Rig, FolderOf(Asset), Rig, Error) || !Asset->SetProgramBytes(Bytes, Rig, Error))
    {
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: cannot reimport %s: %s"), *Filename, *Error);
        return EReimportResult::Failed;
    }
    Asset->AssetImportData->Update(Filename);
    Asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}

int32 UBrainProgramFactory::GetPriority() const
{
    return ImportPriority;
}

URigProgramFactory::URigProgramFactory()
{
    SupportedClass = URigProgramAsset::StaticClass();
    bCreateNew = false;
    bEditorImport = true;
    bText = false;
    Formats.Add(TEXT("rigexec;rigExec baked rig"));
}

UObject* URigProgramFactory::FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
    UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn)
{
    UImportSubsystem* ImportSubsystem = GEditor ? GEditor->GetEditorSubsystem<UImportSubsystem>() : nullptr;
    if (ImportSubsystem)
    {
        ImportSubsystem->BroadcastAssetPreImport(this, InClass, InParent, InName, Type);
    }
    const TArray<uint8> Bytes(Buffer, static_cast<int32>(BufferEnd - Buffer));
    FString Error;
    URigProgramAsset* Asset = nullptr;
    URigProgramAsset* Probe = NewObject<URigProgramAsset>(GetTransientPackage());
    if (Probe->SetRigBytes(Bytes, Error))
    {
        Asset = NewObject<URigProgramAsset>(InParent, InClass, InName, Flags);
        Asset->SetRigBytes(Bytes, Error);
        Asset->UpAxis = DefaultUpAxis;
        Asset->MetersPerUnit = DefaultMetersPerUnit;
        Asset->AssetImportData->Update(GetCurrentFilename());
    }
    else if (Warn)
    {
        Warn->Logf(ELogVerbosity::Error, TEXT("usdBrain: cannot import %s: %s"), *GetCurrentFilename(), *Error);
    }
    if (ImportSubsystem)
    {
        ImportSubsystem->BroadcastAssetPostImport(this, Asset);
    }
    return Asset;
}

bool URigProgramFactory::CanReimport(UObject* Obj, TArray<FString>& OutFilenames)
{
    const URigProgramAsset* Asset = Cast<URigProgramAsset>(Obj);
    if (!Asset || !Asset->AssetImportData)
    {
        return false;
    }
    Asset->AssetImportData->ExtractFilenames(OutFilenames);
    return true;
}

void URigProgramFactory::SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths)
{
    URigProgramAsset* Asset = Cast<URigProgramAsset>(Obj);
    if (Asset && Asset->AssetImportData && NewReimportPaths.Num() == 1)
    {
        Asset->AssetImportData->UpdateFilenameOnly(NewReimportPaths[0]);
    }
}

EReimportResult::Type URigProgramFactory::Reimport(UObject* Obj)
{
    URigProgramAsset* Asset = Cast<URigProgramAsset>(Obj);
    if (!Asset || !Asset->AssetImportData)
    {
        return EReimportResult::Failed;
    }
    const FString Filename = Asset->AssetImportData->GetFirstFilename();
    TArray<uint8> Bytes;
    FString Error;
    if (Filename.IsEmpty() || !FFileHelper::LoadFileToArray(Bytes, *Filename) || !Asset->SetRigBytes(Bytes, Error))
    {
        UE_LOG(LogUsdBrain, Error, TEXT("usdBrain: cannot reimport %s: %s"), *Filename, *Error);
        return EReimportResult::Failed;
    }
    Asset->AssetImportData->Update(Filename);
    Asset->MarkPackageDirty();
    // Brains compiled against the old tables no longer fit: say which.
    for (TObjectIterator<UBrainProgramAsset> It; It; ++It)
    {
        if (It->Rig == Asset && !It->CheckAgainstRig(Error))
        {
            UE_LOG(LogUsdBrain, Warning, TEXT("usdBrain: %s no longer fits the reimported rig %s: %s"), *It->GetPathName(),
                *Asset->GetPathName(), *Error);
        }
    }
    return EReimportResult::Succeeded;
}

int32 URigProgramFactory::GetPriority() const
{
    return ImportPriority;
}

#undef LOCTEXT_NAMESPACE
