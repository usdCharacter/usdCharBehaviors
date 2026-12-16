#include "BrainTypes.h"

FBrainValue FBrainValue::MakeBool(bool bValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Bool;
    Value.bBool = bValue;
    return Value;
}

FBrainValue FBrainValue::MakeEvent(bool bValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Event;
    Value.bBool = bValue;
    return Value;
}

FBrainValue FBrainValue::MakeInt(int32 InValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Int;
    Value.Int = InValue;
    return Value;
}

FBrainValue FBrainValue::MakeFloat(float InValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Float;
    Value.Float = InValue;
    return Value;
}

FBrainValue FBrainValue::MakeFloat2(const FVector2D& InValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Float2;
    Value.Float2 = InValue;
    return Value;
}

FBrainValue FBrainValue::MakeFloat3(const FVector& InValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Float3;
    Value.Float3 = InValue;
    return Value;
}

FBrainValue FBrainValue::MakeQuat(const FQuat& InValue)
{
    FBrainValue Value;
    Value.Type = EBrainValueType::Quat;
    Value.Quat = InValue;
    return Value;
}

FString FBrainValue::ToString() const
{
    switch (Type)
    {
    case EBrainValueType::Bool:
        return bBool ? TEXT("true") : TEXT("false");
    case EBrainValueType::Event:
        return bBool ? TEXT("event") : TEXT("-");
    case EBrainValueType::Int:
        return FString::FromInt(Int);
    case EBrainValueType::Float:
        return FString::SanitizeFloat(Float);
    case EBrainValueType::Float2:
        return FString::Printf(TEXT("(%.3f, %.3f)"), Float2.X, Float2.Y);
    case EBrainValueType::Float3:
        return FString::Printf(TEXT("(%.3f, %.3f, %.3f)"), Float3.X, Float3.Y, Float3.Z);
    case EBrainValueType::Quat:
        return FString::Printf(TEXT("(%.3f, %.3f, %.3f, %.3f)"), Quat.X, Quat.Y, Quat.Z, Quat.W);
    default:
        return TEXT("<invalid>");
    }
}
