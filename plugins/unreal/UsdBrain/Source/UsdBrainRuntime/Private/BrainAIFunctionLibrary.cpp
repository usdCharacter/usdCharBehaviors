#include "BrainAIFunctionLibrary.h"

#include "BrainComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"

UBrainComponent* UBrainAIFunctionLibrary::GetControlledBrain(const AController* Controller)
{
    const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
    return Pawn ? Pawn->FindComponentByClass<UBrainComponent>() : nullptr;
}

bool UBrainAIFunctionLibrary::SetAIInput(const AController* Controller, FName Channel, const FBrainValue& Value, FName Source)
{
    UBrainComponent* Brain = GetControlledBrain(Controller);
    return Brain && Brain->SetHeldInputByName(Channel, Value, Source);
}

bool UBrainAIFunctionLibrary::ClearAIInput(const AController* Controller, FName Channel, FName Source)
{
    UBrainComponent* Brain = GetControlledBrain(Controller);
    return Brain && Brain->ClearHeldInputByName(Channel, Source);
}

bool UBrainAIFunctionLibrary::PushAIInput(const AController* Controller, FName Channel, const FBrainValue& Value, FName Source)
{
    UBrainComponent* Brain = GetControlledBrain(Controller);
    return Brain && Brain->PushInputByName(Channel, Value, Source);
}

bool UBrainAIFunctionLibrary::SetAISourceEnabled(const AController* Controller, FName Source, bool bEnabled)
{
    UBrainComponent* Brain = GetControlledBrain(Controller);
    return Brain && Brain->SetSourceEnabled(Source, bEnabled);
}

bool UBrainAIFunctionLibrary::IsControlledBrainInState(const AController* Controller, FName Machine, FName StateName)
{
    const UBrainComponent* Brain = GetControlledBrain(Controller);
    return Brain && Brain->IsInState(Machine, StateName);
}
