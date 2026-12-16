#pragma once

#include "BrainTypes.h"
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "BrainProgramAsset.generated.h"

class UAssetImportData;
class URigProgramAsset;

/**
 * A compiled usdBrain program (.brainexec), imported. Holds the file's
 * bytes unchanged: the format is little-endian by definition
 * (docs/brainexec-format.md), so the bytes are the same on every platform
 * and cooking copies them as they are. The tables below are read from the
 * program at import, for display and for resolving names in the editor;
 * at run time a UBrainComponent loads the bytes itself.
 *
 * The importer checks the program's rig pin against Rig (the paired
 * URigProgramAsset) and refuses an import that does not fit.
 */
UCLASS(BlueprintType)
class USDBRAINRUNTIME_API UBrainProgramAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    /** The .brainexec file. */
    UPROPERTY()
    TArray<uint8> ProgramBytes;

    /** The rig the program was compiled against; null for a program
     *  pinned to no rig. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Brain")
    TObjectPtr<URigProgramAsset> Rig;

    /** Fixed steps per second. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Program")
    double TickRate = 0.0;

    /** The authored seed (BrainRoot brain:seed), in hexadecimal. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Program")
    FString AuthoredSeed;

    /** The rig table hash the program is pinned to, in hexadecimal; all
     *  zeros for a program bound to no rig. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, AssetRegistrySearchable, Category = "Brain|Program")
    FString RigHash;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Program")
    int32 RigexecFormat = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Program")
    int32 RegistryAbi = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FBrainChannelInfo> Channels;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FName> Sources;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FBrainSlotInfo> Slots;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FBrainTapInfo> Taps;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FBrainOutputInfo> Outputs;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FBrainSensorInfo> Sensors;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FName> Machines;

    /** States, numbered program-wide. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Brain|Tables")
    TArray<FName> States;

#if WITH_EDITORONLY_DATA
    /** Where the program was imported from, for reimport. */
    UPROPERTY(VisibleAnywhere, Instanced, Category = "ImportSettings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

    /**
     * Replaces the bytes with a .brainexec image and refreshes every table.
     * Loads the program with the native library and checks its rig pin
     * against InRig (null: the program must be pinned to no rig). False
     * with the C API's message, and nothing changed, when either refuses.
     */
    bool SetProgramBytes(const TArray<uint8>& Bytes, URigProgramAsset* InRig, FString& OutError);

    /** Checks ProgramBytes against Rig again, as the importer did. */
    bool CheckAgainstRig(FString& OutError) const;

    /** The rig hash ProgramBytes is pinned to, read from the bytes; 0 for
     *  none or for bytes the library refuses. */
    static uint64 ReadRigHash(const TArray<uint8>& Bytes, FString* OutError = nullptr);

    virtual void PostInitProperties() override;
};
