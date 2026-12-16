#pragma once

#include "BrainTypes.h"
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "RigProgramAsset.generated.h"

class UAssetImportData;

/** One joint of a rig, as the importer cached it. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FRigJointInfo
{
    GENERATED_BODY()

    /** The joint's prim path as baked, e.g. /Hero/Rig/Joints/Hips. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    FString Path;

    /** The nearest joint whose path is an ancestor, or INDEX_NONE. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    int32 Parent = INDEX_NONE;
};

/** One host input of a rig: what the brain's rig writes address. */
USTRUCT(BlueprintType)
struct USDBRAINRUNTIME_API FRigHostInputInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    FString Name;

    /** rigExec::RigExecHostValueKind: 0 double, 1 float, 2 bool, 3 int,
     *  4 matrix4d, 6 double3, 7 float3, and the array kinds above 7. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    uint8 Kind = 0;
};

/**
 * A rigExec .rigexec rig, imported. Holds the file's bytes unchanged (the
 * format is platform-independent, so cooking copies them as they are) and
 * the tables the importer read, for display and for the brain import's rig
 * check. A UBrainComponent opens its own runtime reader from the bytes at
 * BeginPlay.
 */
UCLASS(BlueprintType)
class USDBRAINRUNTIME_API URigProgramAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    /** The .rigexec file. */
    UPROPERTY()
    TArray<uint8> RigBytes;

    /** The up axis of the USD stage the rig was baked from. rigExec's
     *  matrices are in the stage's axes; the pose bridge converts them to
     *  Unreal's Z-up. USD's own default is Y. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conventions")
    EBrainUpAxis UpAxis = EBrainUpAxis::Y;

    /** The stage's metersPerUnit. rigExec's matrices are in stage units;
     *  the pose bridge scales them to centimetres. 1 for metres, 0.01 for
     *  centimetres (USD's own fallback when a stage does not say). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conventions", meta = (ClampMin = "0.000001"))
    double MetersPerUnit = 1.0;

    /** Skeleton bone names for rig joints, by joint path, where a bone is
     *  not named as the last element of the joint's path. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pose")
    TMap<FString, FName> JointBoneOverrides;

    /** brain_hash_rig_table of the rig's tables, in hexadecimal: what a
     *  .brainexec compiled against this rig is pinned to. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, AssetRegistrySearchable, Category = "Rig")
    FString TableHash;

    /** The .rigexec format and op registry ABI of the rigExec runtime this
     *  plugin was built with, at import. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    int32 RigexecFormat = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig")
    int32 RegistryAbi = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig|Tables")
    TArray<FRigHostInputInfo> HostInputs;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig|Tables")
    TArray<FString> OpOutputs;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rig|Tables")
    TArray<FRigJointInfo> Joints;

#if WITH_EDITORONLY_DATA
    /** Where the rig was imported from, for reimport. */
    UPROPERTY(VisibleAnywhere, Instanced, Category = "ImportSettings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

    /**
     * Replaces the bytes with a .rigexec image and refreshes every table.
     * Opens the rig with the native library to do so; false with the
     * reason (and nothing changed) when it refuses the file.
     */
    bool SetRigBytes(const TArray<uint8>& Bytes, FString& OutError);

    /** The rig table hash as a number (0 when TableHash is empty). */
    uint64 GetTableHash() const;

    /** The skeleton bone each joint drives: JointBoneOverrides, else the
     *  last element of the joint's path. One name per joint. */
    TArray<FName> GetJointBoneNames() const;

    /** The table hash of a 64-bit hash, as TableHash spells it. */
    static FString FormatHash(uint64 Hash);

    virtual void PostInitProperties() override;
};
