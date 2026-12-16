#ifndef USDBRAIN_GODOT_CORE_VALUES_H
#define USDBRAIN_GODOT_CORE_VALUES_H

/// brain_value construction and the rig host-kind table. No Godot header.

#include "brain_c.h"

#include <cstddef>
#include <cstdint>

namespace usdbrain {

/// A brain_value with every byte zeroed, then typed, so values compare
/// with memcmp as the library's own do.
brain_value MakeBool(bool v);
brain_value MakeInt(int32_t v);
brain_value MakeFloat(float v);
brain_value MakeFloat2(float x, float y);
brain_value MakeFloat3(float x, float y, float z);
brain_value MakeQuatf(float x, float y, float z, float w);
/// An event value: 1 for a trigger, 0 for none.
brain_value MakeEvent(bool fired);
/// The zero of \p type (brain_value_type); an unknown type gives a Float.
brain_value MakeZero(uint8_t type);

/// "bool", "int", "float", "float2", "float3", "quatf", "event", or
/// "unknown".
const char *ValueTypeName(uint8_t type);

/// True when every float component \p v's type uses is finite.
bool IsFinite(const brain_value &v);

/// Bytes of one element of rigExec host kind \p hostKind as the brain
/// sends it through set_rig_input; 0 for a kind it never sends.
size_t HostKindSize(uint8_t hostKind);

/// "double", "float", "bool", "int", "matrix4d", "token", "vec3d",
/// "vec3f" ... as rigExec numbers its RigExecHostValueKind; "unknown"
/// past the last.
const char *HostKindName(uint8_t hostKind);

/// The largest element set_rig_input carries (a matrix4d).
constexpr size_t kMaxHostValueBytes = 16 * sizeof(double);

} // namespace usdbrain

#endif
