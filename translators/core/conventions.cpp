#include "translators/core/conventions.h"

#include "translators/core/json.h"

namespace brainXlate {

namespace {

AxisMap
Make(int a0, int s0, int a1, int s1, int a2, int s2)
{
    AxisMap map;
    map.axis[0] = a0;
    map.sign[0] = s0;
    map.axis[1] = a1;
    map.sign[1] = s1;
    map.axis[2] = a2;
    map.sign[2] = s2;
    return map;
}

} // namespace

AxisMap
AxisMapFor(const std::string &engine, const std::string &upAxis,
           double metersPerUnit)
{
    const bool zUp = upAxis == "Z";
    AxisMap map;
    double perMetre = 1;
    if (engine == "godot") {
        map = zUp ? Make(0, 1, 2, 1, 1, -1) : Make(0, 1, 1, 1, 2, 1);
        map.engineUp = "Y";
    } else if (engine == "unity") {
        map = zUp ? Make(0, 1, 2, 1, 1, 1) : Make(0, 1, 1, 1, 2, -1);
        map.leftHanded = true;
        map.engineUp = "Y";
    } else if (engine == "unreal") {
        map = zUp ? Make(0, 1, 1, -1, 2, 1) : Make(0, 1, 2, 1, 1, 1);
        map.leftHanded = true;
        map.engineUp = "Z";
        perMetre = 100;
    } else {
        map.engineUp = zUp ? "Z" : "Y";
        map.metreScale = metersPerUnit > 0 ? 1 / metersPerUnit : 1;
        map.positionScale = 1;
        return map;
    }
    map.metreScale = perMetre;
    map.positionScale = metersPerUnit * perMetre;
    return map;
}

void
MapDirection(const AxisMap &map, const double in[3], double out[3])
{
    double tmp[3];
    for (int i = 0; i < 3; ++i)
        tmp[i] = map.sign[i] * in[map.axis[i]];
    for (int i = 0; i < 3; ++i)
        out[i] = tmp[i] + 0.0; // no negative zero
}

void
MapPosition(const AxisMap &map, const double in[3], double out[3])
{
    MapDirection(map, in, out);
    for (int i = 0; i < 3; ++i)
        out[i] = out[i] * map.positionScale + 0.0;
}

void
MapVelocity(const AxisMap &map, const double in[3], double out[3])
{
    MapDirection(map, in, out);
    for (int i = 0; i < 3; ++i)
        out[i] = out[i] * map.metreScale + 0.0;
}

std::string
DescribeAxisMap(const AxisMap &map)
{
    static const char *const names[3] = {"x", "y", "z"};
    std::string text = "(x, y, z) -> (";
    for (int i = 0; i < 3; ++i) {
        if (i)
            text += ", ";
        if (map.sign[i] < 0)
            text += "-";
        text += names[map.axis[i]];
    }
    text += "), positions x" + FormatNumber(map.positionScale) +
            ", metres x" + FormatNumber(map.metreScale) +
            (map.leftHanded ? ", left-handed" : ", right-handed") + ", up " +
            map.engineUp;
    return text;
}

} // namespace brainXlate
