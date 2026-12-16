#include "BrainDebug.h"

#include "BrainComponent.h"
#include "DisplayDebugHelpers.h"
#include "Engine/Canvas.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

namespace UsdBrain
{
#if !UE_BUILD_SHIPPING
namespace
{
FDelegateHandle GShowDebugHandle;

void OnShowDebugInfo(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos)
{
    static const FName NameUsdBrain(TEXT("UsdBrain"));
    if (!HUD || !Canvas || !DisplayInfo.IsDisplayOn(NameUsdBrain))
    {
        return;
    }
    // The debug target (ShowDebug's "next target" cycles it), else the
    // player's pawn.
    AActor* Target = HUD->GetCurrentDebugTargetActor();
    if (!Target && HUD->GetOwningPlayerController())
    {
        Target = HUD->GetOwningPlayerController()->GetPawn();
    }
    FDisplayDebugManager& DisplayDebugManager = Canvas->DisplayDebugManager;
    DisplayDebugManager.SetDrawColor(FColor::Yellow);
    DisplayDebugManager.DrawString(TEXT("usdBrain"));
    const UBrainComponent* Brain = Target ? Target->FindComponentByClass<UBrainComponent>() : nullptr;
    if (!Brain)
    {
        DisplayDebugManager.DrawString(FString::Printf(TEXT("  %s has no UBrainComponent"), *GetNameSafe(Target)));
        return;
    }
    TArray<FString> Lines;
    Brain->GetDebugLines(Lines);
    DisplayDebugManager.SetDrawColor(FColor::White);
    for (const FString& Line : Lines)
    {
        DisplayDebugManager.DrawString(Line);
    }
}
} // namespace

void RegisterDebugDisplay()
{
    if (!GShowDebugHandle.IsValid())
    {
        GShowDebugHandle = AHUD::OnShowDebugInfo.AddStatic(&OnShowDebugInfo);
    }
}

void UnregisterDebugDisplay()
{
    if (GShowDebugHandle.IsValid())
    {
        AHUD::OnShowDebugInfo.Remove(GShowDebugHandle);
        GShowDebugHandle.Reset();
    }
}
#else
void RegisterDebugDisplay()
{
}

void UnregisterDebugDisplay()
{
}
#endif
} // namespace UsdBrain
