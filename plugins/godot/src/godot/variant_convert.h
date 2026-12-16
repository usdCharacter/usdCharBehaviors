#ifndef USDBRAIN_GODOT_VARIANT_CONVERT_H
#define USDBRAIN_GODOT_VARIANT_CONVERT_H

/// Between Godot's Variant and the brain's values, and between the core's
/// Xform and Transform3D.

#include "brain_c.h"
#include "core/xform.h"

#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <string>

namespace usdbrain {

/// Converts \p value to a brain_value of \p type:
///   bool  <- bool, int (non-zero)        int    <- int, bool, float (truncated)
///   float <- float, int                  float2 <- Vector2, Vector2i
///   float3 <- Vector3, Vector3i          quatf  <- Quaternion (x, y, z, w)
///   event <- bool or int (non-zero fires)
/// False for any other pairing or a non-finite component.
bool VariantToValue(const godot::Variant &value, uint8_t type, brain_value *out);

/// The Variant of a brain value: bool, int, float, Vector2, Vector3,
/// Quaternion; an event is a bool (true when it fired).
godot::Variant ValueToVariant(const brain_value &value);

/// Godot's Variant::Type a brain_value_type converts from most directly.
godot::Variant::Type VariantTypeOf(uint8_t type);

godot::Transform3D ToTransform3D(const Xform &x);

godot::String ToGodot(const std::string &text);
std::string ToStd(const godot::String &text);

/// BRAIN_NONE as -1, any other index as itself.
inline int64_t IndexToInt(uint32_t index)
{
    return index == BRAIN_NONE ? -1 : int64_t(index);
}

} // namespace usdbrain

#endif
