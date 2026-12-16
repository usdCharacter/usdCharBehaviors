#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

/**
 * Details panel of UBrainProgramAsset: the default property rows plus a
 * "Check Against Rig" button that runs the importer's rig check again
 * (after a rig was reimported or the Rig property changed).
 */
class FBrainProgramAssetDetails : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();

    virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
