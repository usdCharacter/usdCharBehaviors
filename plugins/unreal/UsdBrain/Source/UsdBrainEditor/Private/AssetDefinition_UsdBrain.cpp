#include "AssetDefinition_UsdBrain.h"

#include "BrainProgramAsset.h"
#include "RigProgramAsset.h"

#define LOCTEXT_NAMESPACE "UsdBrainEditor"

FText UAssetDefinition_BrainProgram::GetAssetDisplayName() const
{
    return LOCTEXT("BrainProgramName", "usdBrain Program");
}

FLinearColor UAssetDefinition_BrainProgram::GetAssetColor() const
{
    return FLinearColor(0.2f, 0.6f, 0.4f);
}

TSoftClassPtr<UObject> UAssetDefinition_BrainProgram::GetAssetClass() const
{
    return UBrainProgramAsset::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_BrainProgram::GetAssetCategories() const
{
    static const FAssetCategoryPath Categories[] = {EAssetCategoryPaths::Animation};
    return Categories;
}

FText UAssetDefinition_RigProgram::GetAssetDisplayName() const
{
    return LOCTEXT("RigProgramName", "rigExec Rig");
}

FLinearColor UAssetDefinition_RigProgram::GetAssetColor() const
{
    return FLinearColor(0.6f, 0.4f, 0.2f);
}

TSoftClassPtr<UObject> UAssetDefinition_RigProgram::GetAssetClass() const
{
    return URigProgramAsset::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_RigProgram::GetAssetCategories() const
{
    static const FAssetCategoryPath Categories[] = {EAssetCategoryPaths::Animation};
    return Categories;
}

#undef LOCTEXT_NAMESPACE
