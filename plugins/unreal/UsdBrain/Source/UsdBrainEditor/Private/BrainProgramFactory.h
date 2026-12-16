#pragma once

#include "BrainTypes.h"
#include "CoreMinimal.h"
#include "EditorReimportHandler.h"
#include "Factories/Factory.h"

#include "BrainProgramFactory.generated.h"

class UBrainProgramAsset;
class URigProgramAsset;

/**
 * Imports a .brainexec as a UBrainProgramAsset and reimports it.
 *
 * The rig check happens here, at import, not at play: the program's rig
 * pin (table hash, .rigexec format, op registry ABI) must match an
 * imported URigProgramAsset, found by its TableHash in the asset registry
 * (in the destination folder first). With no such rig asset, or one the
 * C API refuses, the import fails with the C API's message. A program
 * pinned to no rig needs no rig asset.
 */
UCLASS()
class UBrainProgramFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    UBrainProgramFactory();

    //~ Begin UFactory
    virtual UObject* FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context,
        const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn) override;
    //~ End UFactory

    //~ Begin FReimportHandler
    virtual bool CanReimport(UObject* Obj, TArray<FString>& OutFilenames) override;
    virtual void SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths) override;
    virtual EReimportResult::Type Reimport(UObject* Obj) override;
    virtual int32 GetPriority() const override;
    //~ End FReimportHandler
};

/** Imports a .rigexec as a URigProgramAsset and reimports it. */
UCLASS()
class URigProgramFactory : public UFactory, public FReimportHandler
{
    GENERATED_BODY()

public:
    URigProgramFactory();

    /** The stage up axis a new rig asset records (edit it on the asset
     *  afterwards; a .rigexec does not carry it). */
    UPROPERTY(EditAnywhere, Category = "Conventions")
    EBrainUpAxis DefaultUpAxis = EBrainUpAxis::Y;

    /** The stage metersPerUnit a new rig asset records. */
    UPROPERTY(EditAnywhere, Category = "Conventions")
    double DefaultMetersPerUnit = 1.0;

    //~ Begin UFactory
    virtual UObject* FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context,
        const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn) override;
    //~ End UFactory

    //~ Begin FReimportHandler
    virtual bool CanReimport(UObject* Obj, TArray<FString>& OutFilenames) override;
    virtual void SetReimportPaths(UObject* Obj, const TArray<FString>& NewReimportPaths) override;
    virtual EReimportResult::Type Reimport(UObject* Obj) override;
    virtual int32 GetPriority() const override;
    //~ End FReimportHandler
};
