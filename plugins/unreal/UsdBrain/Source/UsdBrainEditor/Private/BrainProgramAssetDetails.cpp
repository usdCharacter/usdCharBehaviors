#include "BrainProgramAssetDetails.h"

#include "BrainProgramAsset.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UsdBrainEditor"

TSharedRef<IDetailCustomization> FBrainProgramAssetDetails::MakeInstance()
{
    return MakeShared<FBrainProgramAssetDetails>();
}

void FBrainProgramAssetDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
    TArray<TWeakObjectPtr<UObject>> Objects;
    DetailBuilder.GetObjectsBeingCustomized(Objects);
    IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Brain"));
    Category.AddCustomRow(LOCTEXT("CheckRigRow", "Check Against Rig"))
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("CheckRig", "Check Against Rig"))
            .ToolTipText(LOCTEXT("CheckRigTip", "Runs the import-time rig check (brain_program_check_rig) against the Rig asset."))
            .OnClicked_Lambda([Objects]()
            {
                for (const TWeakObjectPtr<UObject>& Object : Objects)
                {
                    const UBrainProgramAsset* Asset = Cast<UBrainProgramAsset>(Object.Get());
                    if (!Asset)
                    {
                        continue;
                    }
                    FString Error;
                    const bool bOk = Asset->CheckAgainstRig(Error);
                    FNotificationInfo Info(bOk
                        ? FText::Format(LOCTEXT("CheckRigOk", "{0} fits its rig."), FText::FromString(Asset->GetName()))
                        : FText::Format(LOCTEXT("CheckRigFail", "{0}: {1}"), FText::FromString(Asset->GetName()), FText::FromString(Error)));
                    Info.ExpireDuration = bOk ? 3.0f : 8.0f;
                    TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
                    if (Item.IsValid())
                    {
                        Item->SetCompletionState(bOk ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
                    }
                }
                return FReply::Handled();
            })
        ];
}

#undef LOCTEXT_NAMESPACE
