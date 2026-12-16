#ifndef BRAIN_COMPILE_TESTS_TEST_UTIL_H
#define BRAIN_COMPILE_TESTS_TEST_UTIL_H

/// Shared by the brainCompile tests: a check macro, a small BrainDesc
/// builder, diagnostic lookups and a deep Program comparison.

#include "brainBinary/binary.h"
#include "brainCompile/compile.h"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

namespace braintest {

using namespace brain;

inline int gFailures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__,     \
                        #cond);                                              \
            ++braintest::gFailures;                                          \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        const auto _a = (a);                                                 \
        const auto _b = (b);                                                 \
        if (!(_a == _b)) {                                                   \
            std::printf("%s:%d: CHECK_EQ failed: %s (%lld) != %s (%lld)\n",  \
                        __FILE__, __LINE__, #a, (long long)_a, #b,           \
                        (long long)_b);                                      \
            ++braintest::gFailures;                                          \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (gFailures)
        std::printf("%s: %d check(s) FAILED\n", name, gFailures);
    else
        std::printf("%s: ok\n", name);
    return gFailures ? 1 : 0;
}

/// Builds a BrainDesc; every Add returns the new element's index.
struct Builder {
    BrainDesc d;

    uint32_t Slot(const std::string &label, ValueType type,
                  MergeRule merge = MergeRule::None)
    {
        SlotDesc s;
        s.label = label;
        s.type = type;
        s.initial = Value::Zero(type);
        s.merge = merge;
        d.slots.push_back(s);
        return uint32_t(d.slots.size() - 1);
    }
    uint32_t Source(const std::string &label, SourceKind kind, int32_t priority)
    {
        SourceDesc s;
        s.label = label;
        s.kind = kind;
        s.priority = priority;
        d.sources.push_back(s);
        return uint32_t(d.sources.size() - 1);
    }
    uint32_t Channel(const std::string &label, ValueType type, uint32_t slot,
                     ChannelDirection direction = ChannelDirection::In)
    {
        ChannelDesc c;
        c.label = label;
        c.type = type;
        c.slot = slot;
        c.direction = direction;
        d.channels.push_back(c);
        return uint32_t(d.channels.size() - 1);
    }
    uint32_t Node(const std::string &label, const std::string &op,
                  std::initializer_list<DescRef> inputs = {})
    {
        NodeDesc n;
        n.label = label;
        n.op = op;
        n.inputs = inputs;
        d.nodes.push_back(n);
        return uint32_t(d.nodes.size() - 1);
    }
    uint32_t SlotWrite(DescRef source, uint32_t slot)
    {
        d.slotWrites.push_back({source, slot});
        return uint32_t(d.slotWrites.size() - 1);
    }
    /// The first top-level machine becomes the entry machine.
    uint32_t Machine(const std::string &label, uint32_t parentState = kNone)
    {
        MachineDesc m;
        m.label = label;
        m.parentState = parentState;
        d.machines.push_back(m);
        const uint32_t index = uint32_t(d.machines.size() - 1);
        if (parentState == kNone && d.entryMachine == kNone)
            d.entryMachine = index;
        return index;
    }
    /// The first state of a machine becomes its initial state.
    uint32_t State(const std::string &label, uint32_t machine)
    {
        StateDesc s;
        s.label = label;
        s.machine = machine;
        d.states.push_back(s);
        const uint32_t index = uint32_t(d.states.size() - 1);
        if (machine < d.machines.size() &&
            d.machines[machine].initialState == kNone)
            d.machines[machine].initialState = index;
        return index;
    }
    uint32_t Transition(const std::string &label, uint32_t from, uint32_t to,
                        DescRef guard = DescRef(), int32_t priority = 0)
    {
        TransitionDesc t;
        t.label = label;
        t.from = from;
        t.to = to;
        t.guard = guard;
        t.priority = priority;
        d.transitions.push_back(t);
        return uint32_t(d.transitions.size() - 1);
    }
    uint32_t Output(const OutputDesc &o)
    {
        d.outputs.push_back(o);
        return uint32_t(d.outputs.size() - 1);
    }
    uint32_t RigBinding(const std::string &label, DescRef source,
                        uint32_t rigInput, uint8_t hostKind)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::RigBinding;
        o.source = source;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        return Output(o);
    }
    uint32_t LayerDrive(const std::string &label, uint32_t rigInput,
                        uint8_t hostKind, double value)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::LayerDrive;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        o.value = value;
        return Output(o);
    }
    uint32_t Event(const std::string &label, DescRef trigger)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Event;
        o.trigger = trigger;
        return Output(o);
    }
    uint32_t Locomotion(const std::string &label, DescRef move)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Locomotion;
        o.move = move;
        return Output(o);
    }
    uint32_t Tap(const std::string &label, uint32_t rigOpOutput, ValueType type,
                 uint32_t slot)
    {
        TapDesc t;
        t.label = label;
        t.rigOpOutput = rigOpOutput;
        t.type = type;
        t.slot = slot;
        d.taps.push_back(t);
        return uint32_t(d.taps.size() - 1);
    }
    uint32_t Sensor(const std::string &label, uint32_t resultSlot, double rate)
    {
        SensorDesc s;
        s.label = label;
        s.resultSlot = resultSlot;
        s.rate = rate;
        d.sensors.push_back(s);
        return uint32_t(d.sensors.size() - 1);
    }
    uint32_t Goal(const std::string &label, DescRef score, uint32_t enterState)
    {
        GoalDesc g;
        g.label = label;
        g.score = score;
        g.enterState = enterState;
        d.goals.push_back(g);
        return uint32_t(d.goals.size() - 1);
    }
};

inline void
PrintDiagnostics(const std::vector<Diagnostic> &diags)
{
    for (const Diagnostic &g : diags)
        std::printf("    %s [%s] %s\n",
                    g.severity == Diagnostic::Severity::Error ? "error" : "warning",
                    g.code.c_str(), g.message.c_str());
}

inline int
Count(const std::vector<Diagnostic> &diags, Diagnostic::Severity severity,
      const std::string &code = std::string())
{
    int n = 0;
    for (const Diagnostic &g : diags)
        if (g.severity == severity && (code.empty() || g.code == code))
            ++n;
    return n;
}

/// True when one diagnostic of \p severity has \p code and a message
/// containing every string of \p parts.
inline bool
Has(const std::vector<Diagnostic> &diags, Diagnostic::Severity severity,
    const std::string &code, std::initializer_list<const char *> parts = {})
{
    for (const Diagnostic &g : diags) {
        if (g.severity != severity || g.code != code)
            continue;
        bool all = true;
        for (const char *part : parts)
            all = all && g.message.find(part) != std::string::npos;
        if (all)
            return true;
    }
    return false;
}

/// Compiles \p desc expecting failure with an Error of \p code naming
/// \p parts, and checks the program was left untouched.
inline bool
ExpectErrorAt(const char *file, int line, const BrainDesc &desc,
              const std::string &code, std::initializer_list<const char *> parts)
{
    Program program;
    program.seed = 0x5e17a11e;
    program.opNames.push_back("sentinel");
    std::vector<Diagnostic> diags;
    const bool ok = Compile(desc, &program, &diags);
    const bool untouched = program.seed == 0x5e17a11e &&
                           program.opNames.size() == 1 && program.slots.empty();
    const bool found = Has(diags, Diagnostic::Severity::Error, code, parts);
    if (!ok && untouched && found)
        return true;
    std::printf("%s:%d: expected error [%s]", file, line, code.c_str());
    for (const char *part : parts)
        std::printf(" \"%s\"", part);
    std::printf("; compiled=%d untouched=%d, diagnostics:\n", int(ok),
                int(untouched));
    PrintDiagnostics(diags);
    ++gFailures;
    return false;
}

#define EXPECT_ERROR(desc, code, ...) \
    braintest::ExpectErrorAt(__FILE__, __LINE__, desc, code, {__VA_ARGS__})

/// Compiles \p desc expecting success; prints the diagnostics otherwise.
inline bool
ExpectOkAt(const char *file, int line, const BrainDesc &desc, Program *program,
           std::vector<Diagnostic> *diagnostics = nullptr)
{
    std::vector<Diagnostic> diags;
    Program local;
    const bool ok = Compile(desc, &local, &diags);
    std::string why;
    const bool valid = ok && ValidateProgram(local, &why);
    if (!ok || !valid) {
        std::printf("%s:%d: expected a clean compile; valid=%d %s\n", file, line,
                    int(valid), why.c_str());
        PrintDiagnostics(diags);
        ++gFailures;
    }
    if (program)
        *program = local;
    if (diagnostics)
        *diagnostics = diags;
    return ok && valid;
}

#define EXPECT_OK(desc, ...) \
    braintest::ExpectOkAt(__FILE__, __LINE__, desc, __VA_ARGS__)

// --- deep Program equality -------------------------------------------------

inline bool
Same(const Ref &a, const Ref &b)
{
    return a.kind == b.kind && a.index == b.index && a.constant == b.constant;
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
           Value::Float(a.smoothing) == Value::Float(b.smoothing) &&
           a.holdOnExit == b.holdOnExit &&
           Value::Float(a.value) == Value::Float(b.value) &&
           a.fadeTicks == b.fadeTicks &&
           Value::Float2(a.rangeMin, a.rangeMax) ==
               Value::Float2(b.rangeMin, b.rangeMax) &&
           Same(a.trigger, b.trigger) && a.edge == b.edge &&
           a.windowTicks == b.windowTicks && a.payloadSlots == b.payloadSlots &&
           a.mode == b.mode && Same(a.move, b.move) &&
           a.rootInput == b.rootInput && a.rootHostKind == b.rootHostKind &&
           Value::Float3(a.maxSpeed, a.maxAccel, a.turnRate) ==
               Value::Float3(b.maxSpeed, b.maxAccel, b.turnRate) &&
           a.deterministic == b.deterministic;
}

/// Field-by-field, floats compared bitwise. \p where names the first
/// table that differs.
inline bool
SamePrograms(const Program &a, const Program &b, std::string *where)
{
    auto differ = [where](const char *what) {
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
    if (!SameList(a.sources, b.sources, [](const SourceDef &x, const SourceDef &y) {
            return x.kind == y.kind && x.priority == y.priority &&
                   x.arbitration == y.arbitration && x.enabled == y.enabled &&
                   x.upstream == y.upstream && x.label == y.label;
        }))
        return differ("sources");
    if (!SameList(a.channels, b.channels, [](const ChannelDef &x, const ChannelDef &y) {
            return x.type == y.type && x.direction == y.direction &&
                   x.semantic == y.semantic && x.slot == y.slot &&
                   x.defaultValue == y.defaultValue && x.hasRange == y.hasRange &&
                   Value::Float2(x.rangeMin, x.rangeMax) ==
                       Value::Float2(y.rangeMin, y.rangeMax) &&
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
    if (!SameList(a.machines, b.machines, [](const MachineDef &x, const MachineDef &y) {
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
                   x.reduce == y.reduce &&
                   Value::Float(x.confidence) == Value::Float(y.confidence) &&
                   x.label == y.label;
        }))
        return differ("taps");
    if (!SameList(a.sensors, b.sensors, [](const SensorDef &x, const SensorDef &y) {
            return x.kind == y.kind &&
                   Value::Float2(x.range, x.fov) == Value::Float2(y.range, y.fov) &&
                   x.periodTicks == y.periodTicks &&
                   x.originInput == y.originInput &&
                   x.filterTags == y.filterTags && x.resultSlot == y.resultSlot &&
                   x.label == y.label;
        }))
        return differ("sensors");
    if (!SameList(a.goals, b.goals, [](const GoalDef &x, const GoalDef &y) {
            return Same(x.score, y.score) &&
                   Value::Float(x.weight) == Value::Float(y.weight) &&
                   x.commitTicks == y.commitTicks &&
                   x.enterState == y.enterState && x.label == y.label;
        }))
        return differ("goals");
    return true;
}

} // namespace braintest

#endif
