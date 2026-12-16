#include "core/values.h"

#include <cmath>
#include <cstring>

namespace usdbrain {

namespace {

brain_value
Blank(uint8_t type)
{
    brain_value v;
    std::memset(&v, 0, sizeof(v));
    v.type = type;
    return v;
}

} // namespace

brain_value
MakeBool(bool v)
{
    brain_value r = Blank(BRAIN_BOOL);
    r.i = v ? 1 : 0;
    return r;
}

brain_value
MakeInt(int32_t v)
{
    brain_value r = Blank(BRAIN_INT);
    r.i = v;
    return r;
}

brain_value
MakeFloat(float v)
{
    brain_value r = Blank(BRAIN_FLOAT);
    r.f[0] = v;
    return r;
}

brain_value
MakeFloat2(float x, float y)
{
    brain_value r = Blank(BRAIN_FLOAT2);
    r.f[0] = x;
    r.f[1] = y;
    return r;
}

brain_value
MakeFloat3(float x, float y, float z)
{
    brain_value r = Blank(BRAIN_FLOAT3);
    r.f[0] = x;
    r.f[1] = y;
    r.f[2] = z;
    return r;
}

brain_value
MakeQuatf(float x, float y, float z, float w)
{
    brain_value r = Blank(BRAIN_QUATF);
    r.f[0] = x;
    r.f[1] = y;
    r.f[2] = z;
    r.f[3] = w;
    return r;
}

brain_value
MakeEvent(bool fired)
{
    brain_value r = Blank(BRAIN_EVENT);
    r.i = fired ? 1 : 0;
    return r;
}

brain_value
MakeZero(uint8_t type)
{
    switch (type) {
    case BRAIN_BOOL:
    case BRAIN_INT:
    case BRAIN_FLOAT:
    case BRAIN_FLOAT2:
    case BRAIN_FLOAT3:
    case BRAIN_EVENT:
        return Blank(type);
    case BRAIN_QUATF:
        return MakeQuatf(0, 0, 0, 1);
    default:
        return Blank(BRAIN_FLOAT);
    }
}

const char *
ValueTypeName(uint8_t type)
{
    switch (type) {
    case BRAIN_BOOL: return "bool";
    case BRAIN_INT: return "int";
    case BRAIN_FLOAT: return "float";
    case BRAIN_FLOAT2: return "float2";
    case BRAIN_FLOAT3: return "float3";
    case BRAIN_QUATF: return "quatf";
    case BRAIN_EVENT: return "event";
    default: return "unknown";
    }
}

bool
IsFinite(const brain_value &v)
{
    int used = 0;
    switch (v.type) {
    case BRAIN_FLOAT: used = 1; break;
    case BRAIN_FLOAT2: used = 2; break;
    case BRAIN_FLOAT3: used = 3; break;
    case BRAIN_QUATF: used = 4; break;
    default: used = 0; break;
    }
    for (int k = 0; k < used; ++k)
        if (!std::isfinite(v.f[k]))
            return false;
    return true;
}

size_t
HostKindSize(uint8_t hostKind)
{
    switch (hostKind) {
    case 0: return sizeof(double);
    case 1: return sizeof(float);
    case 2: return sizeof(uint8_t);
    case 3: return sizeof(int32_t);
    case 4: return 16 * sizeof(double);
    case 6: return 3 * sizeof(double);
    case 7: return 3 * sizeof(float);
    default: return 0;
    }
}

const char *
HostKindName(uint8_t hostKind)
{
    static const char *const kNames[] = {
        "double", "float", "bool", "int", "matrix4d", "token",
        "vec3d", "vec3f", "int[]", "float[]", "double[]", "float2[]",
        "float3[]", "double3[]", "matrix4d[]", "token[]", "bool[]", "int3"};
    return hostKind < sizeof(kNames) / sizeof(kNames[0]) ? kNames[hostKind]
                                                          : "unknown";
}

} // namespace usdbrain
