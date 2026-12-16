#include "godot/variant_convert.h"

#include "core/values.h"

#include <godot_cpp/variant/char_string.hpp>
#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector2i.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector3i.hpp>

using namespace godot;

namespace usdbrain {

bool
VariantToValue(const Variant &value, uint8_t type, brain_value *out)
{
    const Variant::Type vt = value.get_type();
    brain_value v;
    switch (type) {
    case BRAIN_BOOL:
        if (vt != Variant::BOOL && vt != Variant::INT)
            return false;
        v = MakeBool(bool(value));
        break;
    case BRAIN_EVENT:
        if (vt != Variant::BOOL && vt != Variant::INT)
            return false;
        v = MakeEvent(bool(value));
        break;
    case BRAIN_INT:
        if (vt != Variant::INT && vt != Variant::BOOL && vt != Variant::FLOAT)
            return false;
        v = MakeInt(int32_t(int64_t(value)));
        break;
    case BRAIN_FLOAT:
        if (vt != Variant::FLOAT && vt != Variant::INT)
            return false;
        v = MakeFloat(float(double(value)));
        break;
    case BRAIN_FLOAT2:
        if (vt == Variant::VECTOR2) {
            const Vector2 p = value;
            v = MakeFloat2(float(p.x), float(p.y));
        } else if (vt == Variant::VECTOR2I) {
            const Vector2i p = value;
            v = MakeFloat2(float(p.x), float(p.y));
        } else {
            return false;
        }
        break;
    case BRAIN_FLOAT3:
        if (vt == Variant::VECTOR3) {
            const Vector3 p = value;
            v = MakeFloat3(float(p.x), float(p.y), float(p.z));
        } else if (vt == Variant::VECTOR3I) {
            const Vector3i p = value;
            v = MakeFloat3(float(p.x), float(p.y), float(p.z));
        } else {
            return false;
        }
        break;
    case BRAIN_QUATF: {
        if (vt != Variant::QUATERNION)
            return false;
        const Quaternion q = value;
        v = MakeQuatf(float(q.x), float(q.y), float(q.z), float(q.w));
        break;
    }
    default:
        return false;
    }
    if (!IsFinite(v))
        return false;
    *out = v;
    return true;
}

Variant
ValueToVariant(const brain_value &v)
{
    switch (v.type) {
    case BRAIN_BOOL:
    case BRAIN_EVENT:
        return Variant(v.i != 0);
    case BRAIN_INT:
        return Variant(int64_t(v.i));
    case BRAIN_FLOAT:
        return Variant(double(v.f[0]));
    case BRAIN_FLOAT2:
        return Variant(Vector2(v.f[0], v.f[1]));
    case BRAIN_FLOAT3:
        return Variant(Vector3(v.f[0], v.f[1], v.f[2]));
    case BRAIN_QUATF:
        return Variant(Quaternion(v.f[0], v.f[1], v.f[2], v.f[3]));
    default:
        return Variant();
    }
}

Variant::Type
VariantTypeOf(uint8_t type)
{
    switch (type) {
    case BRAIN_BOOL:
    case BRAIN_EVENT:
        return Variant::BOOL;
    case BRAIN_INT:
        return Variant::INT;
    case BRAIN_FLOAT:
        return Variant::FLOAT;
    case BRAIN_FLOAT2:
        return Variant::VECTOR2;
    case BRAIN_FLOAT3:
        return Variant::VECTOR3;
    case BRAIN_QUATF:
        return Variant::QUATERNION;
    default:
        return Variant::NIL;
    }
}

Transform3D
ToTransform3D(const Xform &x)
{
    const Basis basis(x.basis[0][0], x.basis[0][1], x.basis[0][2], x.basis[1][0],
                      x.basis[1][1], x.basis[1][2], x.basis[2][0], x.basis[2][1],
                      x.basis[2][2]);
    return Transform3D(basis, Vector3(x.origin[0], x.origin[1], x.origin[2]));
}

String
ToGodot(const std::string &text)
{
    return String::utf8(text.c_str(), int64_t(text.size()));
}

std::string
ToStd(const String &text)
{
    const CharString utf8 = text.utf8();
    return std::string(utf8.get_data(), size_t(utf8.length()));
}

} // namespace usdbrain
