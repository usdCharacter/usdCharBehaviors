#ifndef USDBRAIN_TRANSLATORS_CORE_CONVENTIONS_H
#define USDBRAIN_TRANSLATORS_CORE_CONVENTIONS_H

/// The conventions rule: translators read the stage's upAxis and
/// metersPerUnit and convert. Unreal is Z-up in centimetres and
/// left-handed, Unity Y-up in metres and left-handed, Godot Y-up in metres
/// and right-handed like USD. The axis maps are the ones the engine
/// plugins already use (plugins/*/README.md):
///
/// | Engine | upAxis Y          | upAxis Z           | units per metre |
/// |---|---|---|---|
/// | Godot  | (x, y, z)         | (x, z, -y)         | 1   |
/// | Unity  | (x, y, -z)        | (x, z, y)          | 1   |
/// | Unreal | (x, z, y)         | (x, -y, z)         | 100 |
/// | Omniverse | the stage's own axes and units (USD to USD) | | |

#include <string>

namespace brainXlate {

/// engine[i] = sign[i] * stage[axis[i]] * scale.
struct AxisMap {
    int axis[3] = {0, 1, 2};
    int sign[3] = {1, 1, 1};
    /// Engine units per stage unit (positions): metersPerUnit times the
    /// engine's units per metre.
    double positionScale = 1;
    /// Engine units per metre (brain velocities and speeds are metres per
    /// second whatever the stage's units).
    double metreScale = 1;
    bool leftHanded = false;
    const char *engineUp = "Y";
};

/// The map for \p engine ("godot", "unity", "unreal", "omniverse") from a
/// stage with \p upAxis ("Y" or "Z") and \p metersPerUnit. An unknown
/// engine gets the identity.
AxisMap AxisMapFor(const std::string &engine, const std::string &upAxis,
                   double metersPerUnit);

/// A position in stage units to engine units.
void MapPosition(const AxisMap &map, const double in[3], double out[3]);
/// A velocity in metres per second (the brain's) to engine units per second.
void MapVelocity(const AxisMap &map, const double in[3], double out[3]);
/// A direction (no scale).
void MapDirection(const AxisMap &map, const double in[3], double out[3]);

/// "(x, y, z) -> (x, z, -y), x100": the map as text, for reports.
std::string DescribeAxisMap(const AxisMap &map);

} // namespace brainXlate

#endif
