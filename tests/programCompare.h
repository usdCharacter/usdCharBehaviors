#ifndef USDBRAIN_TESTS_PROGRAM_COMPARE_H
#define USDBRAIN_TESTS_PROGRAM_COMPARE_H

/// Deep equality of two Programs, field by field with floats compared
/// bitwise: what the compiler made against what the file format gave
/// back. Header-only.

#include "brainBinary/program.h"

#include <cstring>
#include <string>
#include <vector>

namespace e2e {

using namespace brain;

inline bool
Same(const Ref &a, const Ref &b)
{
    return a.kind == b.kind && a.index == b.index && a.constant == b.constant;
}

inline bool
SameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

template <class T, class F>
bool
SameList(const std::vector<T> &a, const std::vector<T> &b, F same)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (!same(a[i], b[i]))
            return false;
    return true;
}

inline bool
Same(const OutputDef &a, const OutputDef &b)
{
    return a.kind == b.kind && a.always == b.always && a.label == b.label &&
           Same(a.source, b.source) && a.rigInput == b.rigInput &&
           a.hostKind == b.hostKind && a.targetKind == b.targetKind &&
           a.space == b.space && Same(a.weight, b.weight) &&
           SameBits(a.smoothing, b.smoothing) && a.holdOnExit == b.holdOnExit &&
           SameBits(a.value, b.value) && a.fadeTicks == b.fadeTicks &&
           SameBits(a.rangeMin, b.rangeMin) && SameBits(a.rangeMax, b.rangeMax) &&
           Same(a.trigger, b.trigger) && a.edge == b.edge &&
           a.windowTicks == b.windowTicks && a.payloadSlots == b.payloadSlots &&
           a.mode == b.mode && Same(a.move, b.move) &&
           a.rootInput == b.rootInput && a.rootHostKind == b.rootHostKind &&
           SameBits(a.maxSpeed, b.maxSpeed) && SameBits(a.maxAccel, b.maxAccel) &&
           SameBits(a.turnRate, b.turnRate) &&
           a.deterministic == b.deterministic;
}

/// True when every field of \p a equals \p b's. \p where names the first
/// table that differs.
inline bool
SamePrograms(const Program &a, const Program &b, std::string *where)
{
    const auto differ = [where](const char *what) {
        if (where)
            *where = what;
        return false;
    };
    if (a.formatVersion != b.formatVersion ||
        std::memcmp(&a.tickRate, &b.tickRate, sizeof(double)) != 0 ||
        a.seed != b.seed ||
        a.rig.rigexecFormatVersion != b.rig.rigexecFormatVersion ||
        a.rig.registryAbiVersion != b.rig.registryAbiVersion ||
        a.rig.tableHash != b.rig.tableHash ||
        a.entryMachine != b.entryMachine ||
        a.manipReleaseBlendTicks != b.manipReleaseBlendTicks ||
        a.manipHeldSlot != b.manipHeldSlot || a.opStateWords != b.opStateWords)
        return differ("header");
    if (!SameList(a.slots, b.slots, [](const SlotDef &x, const SlotDef &y) {
            return x.type == y.type && x.initial == y.initial &&
                   x.merge == y.merge && x.label == y.label;
        }))
        return differ("slots");
    if (!SameList(a.sources, b.sources,
                  [](const SourceDef &x, const SourceDef &y) {
                      return x.kind == y.kind && x.priority == y.priority &&
                             x.arbitration == y.arbitration &&
                             x.enabled == y.enabled &&
                             x.upstream == y.upstream && x.label == y.label;
                  }))
        return differ("sources");
    if (!SameList(a.channels, b.channels,
                  [](const ChannelDef &x, const ChannelDef &y) {
                      return x.type == y.type && x.direction == y.direction &&
                             x.semantic == y.semantic && x.slot == y.slot &&
                             x.defaultValue == y.defaultValue &&
                             x.hasRange == y.hasRange &&
                             SameBits(x.rangeMin, y.rangeMin) &&
                             SameBits(x.rangeMax, y.rangeMax) &&
                             x.label == y.label;
                  }))
        return differ("channels");
    if (a.opNames != b.opNames)
        return differ("opNames");
    if (!SameList(a.ops, b.ops, [](const OpDef &x, const OpDef &y) {
            return x.opName == y.opName && x.opVersion == y.opVersion &&
                   SameList(x.inputs, y.inputs,
                            [](const Ref &r, const Ref &s) { return Same(r, s); }) &&
                   x.firstWire == y.firstWire && x.firstState == y.firstState &&
                   x.label == y.label;
        }))
        return differ("ops");
    if (a.wires != b.wires)
        return differ("wires");
    if (!SameList(a.slotWrites, b.slotWrites,
                  [](const SlotWriteDef &x, const SlotWriteDef &y) {
                      return Same(x.source, y.source) && x.slot == y.slot;
                  }))
        return differ("slotWrites");
    if (!SameList(a.machines, b.machines,
                  [](const MachineDef &x, const MachineDef &y) {
                      return x.initialState == y.initialState &&
                             x.parentState == y.parentState &&
                             x.maxTransitionsPerTick == y.maxTransitionsPerTick &&
                             x.states == y.states && x.label == y.label;
                  }))
        return differ("machines");
    if (!SameList(a.states, b.states, [](const StateDef &x, const StateDef &y) {
            return x.machine == y.machine && x.childMachine == y.childMachine &&
                   x.minTicks == y.minTicks && x.resetOnEnter == y.resetOnEnter &&
                   x.onEnter == y.onEnter && x.onUpdate == y.onUpdate &&
                   x.onExit == y.onExit && x.transitions == y.transitions &&
                   x.label == y.label;
        }))
        return differ("states");
    if (!SameList(a.transitions, b.transitions,
                  [](const TransitionDef &x, const TransitionDef &y) {
                      return x.to == y.to && Same(x.guard, y.guard) &&
                             x.priority == y.priority &&
                             x.blendTicks == y.blendTicks && x.curve == y.curve &&
                             x.mode == y.mode &&
                             x.interruptible == y.interruptible &&
                             x.label == y.label;
                  }))
        return differ("transitions");
    if (!SameList(a.outputs, b.outputs,
                  [](const OutputDef &x, const OutputDef &y) { return Same(x, y); }))
        return differ("outputs");
    if (!SameList(a.taps, b.taps, [](const TapDef &x, const TapDef &y) {
            return x.rigOpOutput == y.rigOpOutput && x.slot == y.slot &&
                   x.reduce == y.reduce && SameBits(x.confidence, y.confidence) &&
                   x.label == y.label;
        }))
        return differ("taps");
    if (!SameList(a.sensors, b.sensors,
                  [](const SensorDef &x, const SensorDef &y) {
                      return x.kind == y.kind && SameBits(x.range, y.range) &&
                             SameBits(x.fov, y.fov) &&
                             x.periodTicks == y.periodTicks &&
                             x.originInput == y.originInput &&
                             x.filterTags == y.filterTags &&
                             x.resultSlot == y.resultSlot && x.label == y.label;
                  }))
        return differ("sensors");
    if (!SameList(a.goals, b.goals, [](const GoalDef &x, const GoalDef &y) {
            return Same(x.score, y.score) && SameBits(x.weight, y.weight) &&
                   x.commitTicks == y.commitTicks &&
                   x.enterState == y.enterState && x.label == y.label;
        }))
        return differ("goals");
    return true;
}

} // namespace e2e

#endif
