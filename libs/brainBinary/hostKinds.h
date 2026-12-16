#ifndef BRAIN_BINARY_HOST_KINDS_H
#define BRAIN_BINARY_HOST_KINDS_H

/// Rig host input kinds as a brain sees them, and which brain value types
/// may be written to each. The numbers are rigExec's RigExecHostValueKind;
/// they are repeated here so the USD-free brain band needs no rigExec
/// header. Header-only. ValidateProgram, the compiler and the runtime all
/// use this one table, and brainRig asserts it against rigExec's enum.

#include "brainBinary/value.h"

#include <cstdint>

namespace brain {

inline constexpr uint8_t kHostKindDouble = 0;
inline constexpr uint8_t kHostKindFloat = 1;
inline constexpr uint8_t kHostKindBool = 2;
inline constexpr uint8_t kHostKindInt = 3;
inline constexpr uint8_t kHostKindMatrix4d = 4;
inline constexpr uint8_t kHostKindToken = 5;
inline constexpr uint8_t kHostKindVec3d = 6;
inline constexpr uint8_t kHostKindVec3f = 7;
inline constexpr uint8_t kHostKindIntArray = 8;
inline constexpr uint8_t kHostKindFloatArray = 9;
inline constexpr uint8_t kHostKindDoubleArray = 10;
inline constexpr uint8_t kHostKindVec2fArray = 11;
inline constexpr uint8_t kHostKindVec3fArray = 12;
inline constexpr uint8_t kHostKindVec3dArray = 13;
inline constexpr uint8_t kHostKindMatrix4dArray = 14;
inline constexpr uint8_t kHostKindTokenArray = 15;
inline constexpr uint8_t kHostKindBoolArray = 16;
inline constexpr uint8_t kHostKindVec3i = 17;
inline constexpr uint8_t kHostKindCount = 18;

inline const char *
HostKindName(uint8_t hostKind)
{
    static const char *const names[kHostKindCount] = {
        "double", "float", "bool", "int", "matrix4d", "token",
        "vec3d", "vec3f", "int[]", "float[]", "double[]", "vec2f[]",
        "vec3f[]", "vec3d[]", "matrix4d[]", "token[]", "bool[]", "vec3i"};
    return hostKind < kHostKindCount ? names[hostKind] : "unknown";
}

/// True when a brain value of type \p source can be written to a rig host
/// input of kind \p hostKind:
///   Float  -> Double, Float
///   Bool   -> Bool
///   Int    -> Int
///   Float3 -> Vec3d, Vec3f, Matrix4d (as the translation)
///   Quatf  -> Matrix4d (as the rotation)
/// Everything else is refused: Float2 and Event sources, and Token, Vec3i,
/// array and unknown kinds.
inline bool
CanWriteHostKind(ValueType source, uint8_t hostKind)
{
    switch (source) {
    case ValueType::Float:
        return hostKind == kHostKindDouble || hostKind == kHostKindFloat;
    case ValueType::Bool:
        return hostKind == kHostKindBool;
    case ValueType::Int:
        return hostKind == kHostKindInt;
    case ValueType::Float3:
        return hostKind == kHostKindVec3d || hostKind == kHostKindVec3f ||
               hostKind == kHostKindMatrix4d;
    case ValueType::Quatf:
        return hostKind == kHostKindMatrix4d;
    default:
        return false;
    }
}

/// True for the kinds a LayerDrive may target (a scalar weight).
inline bool
IsScalarFloatHostKind(uint8_t hostKind)
{
    return hostKind == kHostKindDouble || hostKind == kHostKindFloat;
}

} // namespace brain

#endif
