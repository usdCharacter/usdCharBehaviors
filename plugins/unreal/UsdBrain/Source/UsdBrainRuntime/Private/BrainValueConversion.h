#pragma once

#include "BrainTypes.h"

#include "brain_c.h"

namespace UsdBrain
{

/** FBrainValue to brain_value: every byte written, unused components zero. */
inline brain_value ToNative(const FBrainValue& Value)
{
    brain_value Out;
    FMemory::Memzero(&Out, sizeof(Out));
    Out.type = static_cast<uint8_t>(Value.Type);
    switch (Value.Type)
    {
    case EBrainValueType::Bool:
    case EBrainValueType::Event:
        Out.i = Value.bBool ? 1 : 0;
        break;
    case EBrainValueType::Int:
        Out.i = Value.Int;
        break;
    case EBrainValueType::Float:
        Out.f[0] = Value.Float;
        break;
    case EBrainValueType::Float2:
        Out.f[0] = static_cast<float>(Value.Float2.X);
        Out.f[1] = static_cast<float>(Value.Float2.Y);
        break;
    case EBrainValueType::Float3:
        Out.f[0] = static_cast<float>(Value.Float3.X);
        Out.f[1] = static_cast<float>(Value.Float3.Y);
        Out.f[2] = static_cast<float>(Value.Float3.Z);
        break;
    case EBrainValueType::Quat:
        Out.f[0] = static_cast<float>(Value.Quat.X);
        Out.f[1] = static_cast<float>(Value.Quat.Y);
        Out.f[2] = static_cast<float>(Value.Quat.Z);
        Out.f[3] = static_cast<float>(Value.Quat.W);
        break;
    default:
        Out.type = 0xff;
        break;
    }
    return Out;
}

inline FBrainValue FromNative(const brain_value& Value)
{
    FBrainValue Out;
    Out.Type = Value.type <= BRAIN_EVENT ? static_cast<EBrainValueType>(Value.type) : EBrainValueType::Invalid;
    switch (Value.type)
    {
    case BRAIN_BOOL:
    case BRAIN_EVENT:
        Out.bBool = Value.i != 0;
        break;
    case BRAIN_INT:
        Out.Int = Value.i;
        break;
    case BRAIN_FLOAT:
        Out.Float = Value.f[0];
        break;
    case BRAIN_FLOAT2:
        Out.Float2 = FVector2D(Value.f[0], Value.f[1]);
        break;
    case BRAIN_FLOAT3:
        Out.Float3 = FVector(Value.f[0], Value.f[1], Value.f[2]);
        break;
    case BRAIN_QUATF:
        Out.Quat = FQuat(Value.f[0], Value.f[1], Value.f[2], Value.f[3]);
        break;
    default:
        break;
    }
    return Out;
}

inline EBrainValueType ToValueType(uint8_t NativeType)
{
    return NativeType <= BRAIN_EVENT ? static_cast<EBrainValueType>(NativeType) : EBrainValueType::Invalid;
}

/** A brain_c label (UTF-8, may be null) as an FName. */
inline FName LabelToName(const char* Label)
{
    return Label ? FName(UTF8_TO_TCHAR(Label)) : NAME_None;
}

/** Takes a brain_c error string (freeing it) and returns its text. */
inline FString TakeNativeError(char* Error, const TCHAR* Fallback)
{
    FString Text = Error ? FString(UTF8_TO_TCHAR(Error)) : FString(Fallback);
    brain_free_string(Error);
    return Text;
}

} // namespace UsdBrain
