#include "BrainProgramAsset.h"
#include "BrainProgramAssetDetails.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

/** Registers the brain asset's details customization. The factories and
 *  asset definitions are UObjects the editor discovers by class. */
class FUsdBrainEditorModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
        PropertyEditor.RegisterCustomClassLayout(UBrainProgramAsset::StaticClass()->GetFName(),
            FOnGetDetailCustomizationInstance::CreateStatic(&FBrainProgramAssetDetails::MakeInstance));
    }

    virtual void ShutdownModule() override
    {
        if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
        {
            PropertyEditor->UnregisterCustomClassLayout(UBrainProgramAsset::StaticClass()->GetFName());
        }
    }
};

IMPLEMENT_MODULE(FUsdBrainEditorModule, UsdBrainEditor)
