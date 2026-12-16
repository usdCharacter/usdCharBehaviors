#ifndef BRAIN_BINARY_VALUE_H
#define BRAIN_BINARY_VALUE_H

/// The value types a brain slot, wire, channel or constant can hold.
/// USD-free. Numbers are part of the .brainexec format: never renumber.

#include <cstdint>
#include <cstring>

namespace brain {

enum class ValueType : uint8_t {
    Bool = 0,   // i: 0 or 1
    Int = 1,    // i
    Float = 2,  // f[0]
    Float2 = 3, // f[0..1]
    Float3 = 4, // f[0..2]
    Quatf = 5,  // f[0..3] = (x, y, z, w)
    Event = 6,  // i: 1 on the tick it fires, else 0
};
inline constexpr uint8_t kValueTypeCount = 7;

inline const char *
ValueTypeName(ValueType t)
{
    static const char *const names[kValueTypeCount] = {
        "bool", "int", "float", "float2", "float3", "quatf", "event"};
    return uint8_t(t) < kValueTypeCount ? names[uint8_t(t)] : "unknown";
}

/// Float components a type carries; 0 for the integer-stored types.
inline int
ValueTypeFloatCount(ValueType t)
{
    switch (t) {
    case ValueType::Float: return 1;
    case ValueType::Float2: return 2;
    case ValueType::Float3: return 3;
    case ValueType::Quatf: return 4;
    default: return 0;
    }
}

/// One typed value. Unused components are always zero, so two equal values
/// are bitwise equal and a snapshot is a plain copy.
struct Value {
    ValueType type = ValueType::Float;
    int32_t i = 0;
    float f[4] = {0, 0, 0, 0};

    static Value Bool(bool v) { Value x; x.type = ValueType::Bool; x.i = v; return x; }
    static Value Int(int32_t v) { Value x; x.type = ValueType::Int; x.i = v; return x; }
    static Value Event(bool v) { Value x; x.type = ValueType::Event; x.i = v; return x; }
    static Value Float(float a) { Value x; x.f[0] = a; return x; }
    static Value Float2(float a, float b) { Value x; x.type = ValueType::Float2; x.f[0] = a; x.f[1] = b; return x; }
    static Value Float3(float a, float b, float c) { Value x; x.type = ValueType::Float3; x.f[0] = a; x.f[1] = b; x.f[2] = c; return x; }
    static Value Quatf(float qx, float qy, float qz, float qw) { Value x; x.type = ValueType::Quatf; x.f[0] = qx; x.f[1] = qy; x.f[2] = qz; x.f[3] = qw; return x; }
    /// The zero of \p t (identity for Quatf).
    static Value Zero(ValueType t) { Value x; x.type = t; if (t == ValueType::Quatf) x.f[3] = 1; return x; }

    bool AsBool() const { return ValueTypeFloatCount(type) ? f[0] != 0 : i != 0; }

    /// Bitwise equality (NaN equals the same NaN, +0 differs from -0).
    friend bool operator==(const Value &a, const Value &b)
    {
        return a.type == b.type && a.i == b.i &&
               std::memcmp(a.f, b.f, sizeof(a.f)) == 0;
    }
    friend bool operator!=(const Value &a, const Value &b) { return !(a == b); }
};

} // namespace brain

#endif
