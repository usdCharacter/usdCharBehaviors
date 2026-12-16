#ifndef BRAIN_BINARY_TESTS_TEST_PROGRAM_H
#define BRAIN_BINARY_TESTS_TEST_PROGRAM_H

/// Shared by the brainBinary tests: a check macro, a Program that sets
/// every field of every struct to a non-default value and passes
/// ValidateProgram, and a field-by-field comparison.

#include "brainBinary/binary.h"
#include "brainBinary/binaryInternal.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace brainTest {

inline int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__,      \
                         __LINE__, #cond);                                   \
            ++brainTest::g_failures;                                         \
        }                                                                    \
    } while (0)

/// Checks that \p text contains \p part and prints both when it does not.
#define CHECK_CONTAINS(text, part)                                           \
    do {                                                                     \
        if (std::string(text).find(part) == std::string::npos) {             \
            std::fprintf(stderr, "%s:%d: \"%s\" does not contain \"%s\"\n",  \
                         __FILE__, __LINE__, std::string(text).c_str(),      \
                         part);                                              \
            ++brainTest::g_failures;                                         \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (g_failures)
        std::fprintf(stderr, "%s: %d check(s) failed\n", name, g_failures);
    else
        std::printf("%s: ok\n", name);
    return g_failures ? 1 : 0;
}

/// A heap copy of exactly \p size bytes, so that a read one byte past the
/// end is a heap overflow the sanitizers see.
inline std::unique_ptr<uint8_t[]>
ExactCopy(const uint8_t *bytes, size_t size)
{
    std::unique_ptr<uint8_t[]> copy = std::make_unique<uint8_t[]>(size ? size : 1);
    if (size)
        std::memcpy(copy.get(), bytes, size);
    return copy;
}

/// ReadProgram on an exact-size heap copy of \p image.
inline bool
ReadExact(const std::vector<uint8_t> &image, brain::Program *program,
          std::string *error)
{
    const std::unique_ptr<uint8_t[]> copy = ExactCopy(image.data(), image.size());
    return brain::ReadProgram(copy.get(), image.size(), program, error);
}

inline float
FloatFromBits(uint32_t bits)
{
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

inline brain::Ref
ConstRef(const brain::Value &v)
{
    brain::Ref r;
    r.kind = brain::RefKind::Const;
    r.index = 0x01020304u; // unused by a constant, still stored
    r.constant = v;
    return r;
}

inline brain::Ref
SlotRef(uint32_t slot)
{
    brain::Ref r;
    r.kind = brain::RefKind::Slot;
    r.index = slot;
    r.constant = brain::Value::Int(-int32_t(slot) - 1); // unused, still stored
    return r;
}

inline brain::Ref
WireRef(uint32_t wire)
{
    brain::Ref r;
    r.kind = brain::RefKind::Wire;
    r.index = wire;
    r.constant = brain::Value::Float2(0.5f, float(wire));
    return r;
}

/// An output with every field away from its default. Callers then set the
/// fields ValidateProgram reads for the kind they want.
inline brain::OutputDef
BusyOutput(const std::string &label)
{
    using namespace brain;
    OutputDef o;
    o.kind = OutputKind::Locomotion;
    o.always = false;
    o.label = label;
    o.source = WireRef(0);
    o.rigInput = 7;
    o.hostKind = 7; // vec3f
    o.targetKind = TargetKind::IkGoal;
    o.space = Space::World;
    o.weight = SlotRef(1);
    o.smoothing = 0.125f;
    o.holdOnExit = true;
    o.value = 0.75f;
    o.fadeTicks = 30;
    o.rangeMin = -1.5f;
    o.rangeMax = 2.5f;
    o.trigger = SlotRef(0);
    o.edge = EventEdge::Falling;
    o.windowTicks = 6;
    o.payloadSlots = {1, 5, 3};
    o.mode = LocomotionMode::Learned;
    o.move = SlotRef(2);
    o.rootInput = 4;
    o.rootHostKind = 6; // vec3d
    o.maxSpeed = 3.5f;
    o.maxAccel = 20.25f;
    o.turnRate = 90.5f;
    o.deterministic = false;
    return o;
}

inline brain::Program
BuildRichProgram()
{
    using namespace brain;
    Program p;
    p.tickRate = 59.94;
    p.seed = 0xdeadbeefcafef00dull;
    p.rig.rigexecFormatVersion = 7;
    p.rig.registryAbiVersion = 12;
    p.rig.tableHash = 0x0123456789abcdefull;
    p.entryMachine = 0;
    p.manipReleaseBlendTicks = 18;
    p.manipHeldSlot = 0;
    p.opStateWords = 5;

    auto slot = [&p](const Value &initial, MergeRule merge, const std::string &label) {
        SlotDef s;
        s.type = initial.type;
        s.initial = initial;
        s.merge = merge;
        s.label = label;
        p.slots.push_back(s);
    };
    slot(Value::Bool(true), MergeRule::Or, "held");                       // 0
    slot(Value::Float(1.5f), MergeRule::Max, "speed");                    // 1
    slot(Value::Float2(0.25f, -0.5f), MergeRule::None, "moveDir");        // 2
    // -0, a NaN with a payload and an infinity must survive bit for bit.
    slot(Value::Float3(-0.0f, FloatFromBits(0x7fc12345u), FloatFromBits(0xff800000u)),
         MergeRule::Sum, "target");                                       // 3
    slot(Value::Quatf(0.5f, -0.5f, 0.5f, -0.5f), MergeRule::None, "aim"); // 4
    slot(Value::Int(-7), MergeRule::Sum, "count");                        // 5
    slot(Value::Event(true), MergeRule::Or, "jump");                      // 6
    slot(Value::Bool(false), MergeRule::None, std::string("fire\0d", 6)); // 7

    const SourceKind kinds[] = {SourceKind::Ai, SourceKind::Network,
                                SourceKind::Timeline, SourceKind::Script,
                                SourceKind::Player};
    const Arbitration arbs[] = {Arbitration::Blend, Arbitration::Max,
                                Arbitration::Override};
    for (int k = 0; k < 5; ++k) {
        SourceDef s;
        s.kind = kinds[k];
        s.priority = k * 7 - 9;
        s.arbitration = arbs[k % 3];
        s.enabled = k % 2 == 1;
        s.upstream = k % 2 == 0;
        s.label = "source" + std::to_string(k);
        p.sources.push_back(s);
    }

    {
        ChannelDef c;
        c.type = ValueType::Float2;
        c.direction = ChannelDirection::In;
        c.semantic = ChannelSemantic::Move;
        c.slot = 2;
        c.defaultValue = Value::Float2(0.1f, 0.2f);
        c.hasRange = true;
        c.rangeMin = -1;
        c.rangeMax = 1;
        c.label = "move";
        p.channels.push_back(c);
        c.type = ValueType::Event;
        c.direction = ChannelDirection::Out;
        c.semantic = ChannelSemantic::Action;
        c.slot = 7; // an event channel may fill a bool slot
        c.defaultValue = Value::Event(true);
        c.hasRange = false;
        c.rangeMin = 3;
        c.rangeMax = 4;
        c.label = "fire";
        p.channels.push_back(c);
        c.type = ValueType::Quatf;
        c.semantic = ChannelSemantic::Look;
        c.slot = 4;
        c.defaultValue = Value::Quatf(0, 0, 0, 1);
        c.label = "look";
        p.channels.push_back(c);
    }

    p.opNames = {"brain.add", "brain.compare", ""};
    p.wires = {ValueType::Float, ValueType::Bool, ValueType::Float2,
               ValueType::Float3, ValueType::Quatf, ValueType::Int,
               ValueType::Event};
    {
        OpDef o;
        o.opName = 1;
        o.opVersion = 3;
        o.inputs = {SlotRef(1), ConstRef(Value::Float(2.5f)), Ref()};
        o.firstWire = 0;
        o.firstState = 2;
        o.label = "faster";
        p.ops.push_back(o);
        o.opName = 0;
        o.opVersion = 0xfffe;
        o.inputs = {WireRef(0), ConstRef(Value::Quatf(0.1f, 0.2f, 0.3f, 0.4f))};
        o.firstWire = 2;
        o.firstState = 5;
        o.label = "sum";
        p.ops.push_back(o);
    }

    {
        SlotWriteDef w;
        w.source = WireRef(0);
        w.slot = 1;
        p.slotWrites.push_back(w);
        w.source = ConstRef(Value::Int(42));
        w.slot = 5;
        p.slotWrites.push_back(w);
        w.source = SlotRef(0);
        w.slot = 7;
        p.slotWrites.push_back(w);
    }

    {
        MachineDef m;
        m.initialState = 1;
        m.parentState = kNone;
        m.maxTransitionsPerTick = 3;
        m.states = {0, 1};
        m.label = "root";
        p.machines.push_back(m);
        m.initialState = 2;
        m.parentState = 1;
        m.maxTransitionsPerTick = 2;
        m.states = {2, 3};
        m.label = "sub";
        p.machines.push_back(m);
    }
    {
        StateDef s;
        s.machine = 0;
        s.childMachine = kNone;
        s.minTicks = 4;
        s.resetOnEnter = false;
        s.onEnter = {0};
        s.onUpdate = {1, 2};
        s.onExit = {3, 0, 1};
        s.transitions = {0};
        s.label = "idle";
        p.states.push_back(s);
        s = StateDef();
        s.machine = 0;
        s.childMachine = 1;
        s.minTicks = 1;
        s.transitions = {1};
        s.label = "move";
        p.states.push_back(s);
        s = StateDef();
        s.machine = 1;
        s.minTicks = 2;
        s.resetOnEnter = false;
        s.onUpdate = {3};
        s.transitions = {2};
        s.label = "walk";
        p.states.push_back(s);
        s = StateDef();
        s.machine = 1;
        s.transitions = {3, 2};
        s.label = "run";
        p.states.push_back(s);
    }
    {
        TransitionDef t;
        t.to = 1;
        t.guard = WireRef(1);
        t.priority = -5;
        t.blendTicks = 12;
        t.curve = BlendCurve::EaseOut;
        t.mode = BlendMode::Inertialize;
        t.interruptible = false;
        t.inertializers = {0, 1};
        t.label = "idle>move";
        p.transitions.push_back(t);
        t = TransitionDef();
        t.to = 0;
        t.priority = 8;
        t.curve = BlendCurve::Linear;
        t.label = "move>idle";
        p.transitions.push_back(t);
        t = TransitionDef();
        t.to = 3;
        t.guard = SlotRef(0);
        t.blendTicks = 3;
        t.curve = BlendCurve::EaseIn;
        t.label = "walk>run";
        p.transitions.push_back(t);
        t = TransitionDef();
        t.to = 2;
        t.guard = ConstRef(Value::Bool(true));
        t.label = "run>walk";
        p.transitions.push_back(t);
    }

    {
        OutputDef o = BusyOutput("hand");
        o.kind = OutputKind::RigBinding;
        o.source = WireRef(3);
        p.outputs.push_back(o); // 0
        o = BusyOutput("additive");
        o.kind = OutputKind::LayerDrive;
        o.source = Ref();
        o.rigInput = 8;
        o.hostKind = 1; // float
        p.outputs.push_back(o); // 1
        o = BusyOutput("footstep");
        o.kind = OutputKind::Event;
        p.outputs.push_back(o); // 2
        o = BusyOutput("walker");
        o.kind = OutputKind::Locomotion;
        p.outputs.push_back(o); // 3
        // Named by no state, so always on; the rest stays at defaults.
        o = OutputDef();
        o.label = "head";
        o.source = ConstRef(Value::Quatf(0, 0.7071f, 0, 0.7071f));
        o.rigInput = 1;
        o.hostKind = 4; // matrix4d
        o.targetKind = TargetKind::MoverInput;
        o.space = Space::Parent;
        o.weight = ConstRef(Value::Float(0.5f));
        o.edge = EventEdge::Level;
        o.mode = LocomotionMode::Procedural;
        p.outputs.push_back(o); // 4
        o = OutputDef();
        o.kind = OutputKind::Locomotion;
        o.label = "mover";
        o.targetKind = TargetKind::HostInput;
        o.mode = LocomotionMode::RootMotion;
        o.move = WireRef(3);
        p.outputs.push_back(o); // 5
        // A clip drive with every clip field set and no layer of its own.
        o = OutputDef();
        o.kind = OutputKind::LayerDrive;
        o.label = "walkClip";
        o.clipTimeInput = 20;
        o.clipTimeHostKind = 0; // double
        o.clipWeightInput = 21;
        o.clipWeightHostKind = 1; // float
        o.clipParamInput = 22;
        o.clipParamHostKind = 1;
        o.clipParamInputY = 23;
        o.clipParamYHostKind = 0;
        o.clipLength = 1.2345678901234567;
        o.rate = ConstRef(Value::Float(-0.5f));
        o.rateValue = 2.5f;
        o.param = ConstRef(Value::Float2(0.25f, -0.75f));
        o.loop = LoopMode::PingPong;
        o.syncGroup = 3;
        o.syncRole = SyncRole::Follower;
        p.outputs.push_back(o); // 6
    }
    p.manipCommit = ManipCommit::Layer;
    p.manipLayerInput = 8;
    p.manipPauseWhileHeld = true;
    p.innerRate = 999.5;
    p.upAxis = UpAxis::Z;
    p.metersPerUnit = 0.0254;
    {
        InertializeDef i;
        i.triggerInput = 30;
        i.triggerHostKind = 3; // int
        i.durationInput = 31;
        i.durationHostKind = 1; // float
        i.label = "body";
        p.inertializers.push_back(i);
        i.triggerInput = 32;
        i.durationInput = 33;
        i.durationHostKind = 0; // double
        i.label = "face";
        p.inertializers.push_back(i);
    }
    {
        SafetyDef f;
        f.guards = {0, 4};
        f.maxVelocity = 1.25;
        f.maxTorque = 40.5;
        f.lowerLimits = {-1.5, -0.25};
        f.upperLimits = {1.5, 2.75};
        f.watchdog = 0.05;
        f.estop = true;
        f.onTrip = OnTrip::Damp;
        f.label = "safety";
        p.safeties.push_back(f);
        f = SafetyDef();
        f.onTrip = OnTrip::ZeroTorque;
        f.label = "spare";
        p.safeties.push_back(f);
    }
    {
        HardwareBridgeDef b;
        b.kind = BridgeKind::Custom;
        b.safety = 0;
        b.rate = 500.25;
        b.label = "ros2";
        BridgeJointDef j;
        j.source = JointSource::PoseMatrix;
        j.index = 4;
        j.parent = 3;
        j.axis[0] = 0;
        j.axis[1] = 0.5f;
        j.axis[2] = -2;
        j.rigJoint = "/G1/Rig/LHip_jnt";
        j.hardwareJoint = "left_hip_pitch_joint";
        b.joints.push_back(j);
        j = BridgeJointDef();
        j.source = JointSource::RigInput;
        j.index = 1;
        j.rigJoint = "knee";
        j.hardwareJoint = "left_knee_joint";
        b.joints.push_back(j);
        p.bridges.push_back(b);
    }

    {
        TapDef t;
        t.rigOpOutput = 11;
        t.slot = 0;
        t.reduce = TapReduce::All;
        t.confidence = 0.25f;
        t.label = "grounded";
        p.taps.push_back(t);
        t.rigOpOutput = 2;
        t.slot = 1;
        t.reduce = TapReduce::Min;
        t.confidence = 0.5f;
        t.label = "reach";
        p.taps.push_back(t);
    }
    {
        SensorDef s;
        s.kind = SensorKind::Hearing;
        s.range = 30.5f;
        s.fov = 200;
        s.periodTicks = 5;
        s.originInput = 9;
        s.filterTags = {"enemy", "", std::string("lo\0ud", 5)};
        s.resultSlot = 3;
        s.label = "ears";
        p.sensors.push_back(s);
        s = SensorDef();
        s.kind = SensorKind::Proximity;
        s.resultSlot = 1;
        s.label = "near";
        p.sensors.push_back(s);
    }
    {
        GoalDef g;
        g.score = WireRef(0);
        g.weight = 2.5f;
        g.commitTicks = 45;
        g.enterState = 2;
        g.label = "flee";
        p.goals.push_back(g);
        g.score = ConstRef(Value::Float(0.125f));
        g.weight = 0.5f;
        g.commitTicks = 1;
        g.enterState = 0;
        g.label = "rest";
        p.goals.push_back(g);
    }
    return p;
}

// Field-by-field comparison. Floats compare by bit pattern. On the first
// difference `where` names the field.

struct Differ {
    std::string where;

    bool Note(const std::string &path)
    {
        if (where.empty())
            where = path;
        return false;
    }
    template <class T> bool Plain(const T &a, const T &b, const std::string &path)
    {
        return a == b ? true : Note(path);
    }
    bool Bits(float a, float b, const std::string &path)
    {
        return std::memcmp(&a, &b, sizeof(a)) == 0 ? true : Note(path);
    }
    bool Bits(double a, double b, const std::string &path)
    {
        return std::memcmp(&a, &b, sizeof(a)) == 0 ? true : Note(path);
    }
    bool Same(const brain::Value &a, const brain::Value &b, const std::string &path)
    {
        return Plain(a.type, b.type, path + ".type") && Plain(a.i, b.i, path + ".i") &&
               Bits(a.f[0], b.f[0], path + ".f[0]") && Bits(a.f[1], b.f[1], path + ".f[1]") &&
               Bits(a.f[2], b.f[2], path + ".f[2]") && Bits(a.f[3], b.f[3], path + ".f[3]");
    }
    bool Same(const brain::Ref &a, const brain::Ref &b, const std::string &path)
    {
        return Plain(a.kind, b.kind, path + ".kind") &&
               Plain(a.index, b.index, path + ".index") &&
               Same(a.constant, b.constant, path + ".constant");
    }
#define BRAIN_TEST_PLAIN(f) Plain(a.f, b.f, path + "." #f)
#define BRAIN_TEST_BITS(f) Bits(a.f, b.f, path + "." #f)
#define BRAIN_TEST_SAME(f) Same(a.f, b.f, path + "." #f)
    bool Same(const brain::SlotDef &a, const brain::SlotDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(type) && BRAIN_TEST_SAME(initial) &&
               BRAIN_TEST_PLAIN(merge) && BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::SourceDef &a, const brain::SourceDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(kind) && BRAIN_TEST_PLAIN(priority) &&
               BRAIN_TEST_PLAIN(arbitration) && BRAIN_TEST_PLAIN(enabled) &&
               BRAIN_TEST_PLAIN(upstream) && BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::ChannelDef &a, const brain::ChannelDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(type) && BRAIN_TEST_PLAIN(direction) &&
               BRAIN_TEST_PLAIN(semantic) && BRAIN_TEST_PLAIN(slot) &&
               BRAIN_TEST_SAME(defaultValue) && BRAIN_TEST_PLAIN(hasRange) &&
               BRAIN_TEST_BITS(rangeMin) && BRAIN_TEST_BITS(rangeMax) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::OpDef &a, const brain::OpDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(opName) && BRAIN_TEST_PLAIN(opVersion) &&
               BRAIN_TEST_SAME(inputs) && BRAIN_TEST_PLAIN(firstWire) &&
               BRAIN_TEST_PLAIN(firstState) && BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::SlotWriteDef &a, const brain::SlotWriteDef &b, const std::string &path)
    {
        return BRAIN_TEST_SAME(source) && BRAIN_TEST_PLAIN(slot);
    }
    bool Same(const brain::MachineDef &a, const brain::MachineDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(initialState) && BRAIN_TEST_PLAIN(parentState) &&
               BRAIN_TEST_PLAIN(maxTransitionsPerTick) && BRAIN_TEST_PLAIN(states) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::StateDef &a, const brain::StateDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(machine) && BRAIN_TEST_PLAIN(childMachine) &&
               BRAIN_TEST_PLAIN(minTicks) && BRAIN_TEST_PLAIN(resetOnEnter) &&
               BRAIN_TEST_PLAIN(onEnter) && BRAIN_TEST_PLAIN(onUpdate) &&
               BRAIN_TEST_PLAIN(onExit) && BRAIN_TEST_PLAIN(transitions) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::TransitionDef &a, const brain::TransitionDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(to) && BRAIN_TEST_SAME(guard) &&
               BRAIN_TEST_PLAIN(priority) && BRAIN_TEST_PLAIN(blendTicks) &&
               BRAIN_TEST_PLAIN(curve) && BRAIN_TEST_PLAIN(mode) &&
               BRAIN_TEST_PLAIN(interruptible) && BRAIN_TEST_PLAIN(label) &&
               BRAIN_TEST_PLAIN(inertializers);
    }
    bool Same(const brain::InertializeDef &a, const brain::InertializeDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(triggerInput) && BRAIN_TEST_PLAIN(triggerHostKind) &&
               BRAIN_TEST_PLAIN(durationInput) && BRAIN_TEST_PLAIN(durationHostKind) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const double &a, const double &b, const std::string &path)
    {
        return Bits(a, b, path);
    }
    bool Same(const brain::SafetyDef &a, const brain::SafetyDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(guards) && BRAIN_TEST_BITS(maxVelocity) &&
               BRAIN_TEST_BITS(maxTorque) && BRAIN_TEST_SAME(lowerLimits) &&
               BRAIN_TEST_SAME(upperLimits) && BRAIN_TEST_BITS(watchdog) &&
               BRAIN_TEST_PLAIN(estop) && BRAIN_TEST_PLAIN(onTrip) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::BridgeJointDef &a, const brain::BridgeJointDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(source) && BRAIN_TEST_PLAIN(index) &&
               BRAIN_TEST_PLAIN(parent) && BRAIN_TEST_BITS(axis[0]) &&
               BRAIN_TEST_BITS(axis[1]) && BRAIN_TEST_BITS(axis[2]) &&
               BRAIN_TEST_PLAIN(rigJoint) && BRAIN_TEST_PLAIN(hardwareJoint);
    }
    bool Same(const brain::HardwareBridgeDef &a, const brain::HardwareBridgeDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(kind) && BRAIN_TEST_PLAIN(safety) &&
               BRAIN_TEST_SAME(joints) && BRAIN_TEST_BITS(rate) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::OutputDef &a, const brain::OutputDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(kind) && BRAIN_TEST_PLAIN(always) &&
               BRAIN_TEST_PLAIN(label) && BRAIN_TEST_SAME(source) &&
               BRAIN_TEST_PLAIN(rigInput) && BRAIN_TEST_PLAIN(hostKind) &&
               BRAIN_TEST_PLAIN(targetKind) && BRAIN_TEST_PLAIN(space) &&
               BRAIN_TEST_SAME(weight) && BRAIN_TEST_BITS(smoothing) &&
               BRAIN_TEST_PLAIN(holdOnExit) && BRAIN_TEST_BITS(value) &&
               BRAIN_TEST_PLAIN(fadeTicks) && BRAIN_TEST_BITS(rangeMin) &&
               BRAIN_TEST_BITS(rangeMax) && BRAIN_TEST_SAME(trigger) &&
               BRAIN_TEST_PLAIN(edge) && BRAIN_TEST_PLAIN(windowTicks) &&
               BRAIN_TEST_PLAIN(payloadSlots) && BRAIN_TEST_PLAIN(mode) &&
               BRAIN_TEST_SAME(move) && BRAIN_TEST_PLAIN(rootInput) &&
               BRAIN_TEST_PLAIN(rootHostKind) && BRAIN_TEST_BITS(maxSpeed) &&
               BRAIN_TEST_BITS(maxAccel) && BRAIN_TEST_BITS(turnRate) &&
               BRAIN_TEST_PLAIN(deterministic) &&
               BRAIN_TEST_PLAIN(clipTimeInput) && BRAIN_TEST_PLAIN(clipTimeHostKind) &&
               BRAIN_TEST_PLAIN(clipWeightInput) && BRAIN_TEST_PLAIN(clipWeightHostKind) &&
               BRAIN_TEST_PLAIN(clipParamInput) && BRAIN_TEST_PLAIN(clipParamHostKind) &&
               BRAIN_TEST_PLAIN(clipParamInputY) && BRAIN_TEST_PLAIN(clipParamYHostKind) &&
               BRAIN_TEST_BITS(clipLength) && BRAIN_TEST_SAME(rate) &&
               BRAIN_TEST_BITS(rateValue) && BRAIN_TEST_SAME(param) &&
               BRAIN_TEST_PLAIN(loop) && BRAIN_TEST_PLAIN(syncGroup) &&
               BRAIN_TEST_PLAIN(syncRole);
    }
    bool Same(const brain::TapDef &a, const brain::TapDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(rigOpOutput) && BRAIN_TEST_PLAIN(slot) &&
               BRAIN_TEST_PLAIN(reduce) && BRAIN_TEST_BITS(confidence) &&
               BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::SensorDef &a, const brain::SensorDef &b, const std::string &path)
    {
        return BRAIN_TEST_PLAIN(kind) && BRAIN_TEST_BITS(range) &&
               BRAIN_TEST_BITS(fov) && BRAIN_TEST_PLAIN(periodTicks) &&
               BRAIN_TEST_PLAIN(originInput) && BRAIN_TEST_PLAIN(filterTags) &&
               BRAIN_TEST_PLAIN(resultSlot) && BRAIN_TEST_PLAIN(label);
    }
    bool Same(const brain::GoalDef &a, const brain::GoalDef &b, const std::string &path)
    {
        return BRAIN_TEST_SAME(score) && BRAIN_TEST_BITS(weight) &&
               BRAIN_TEST_PLAIN(commitTicks) && BRAIN_TEST_PLAIN(enterState) &&
               BRAIN_TEST_PLAIN(label);
    }
    template <class T>
    bool Same(const std::vector<T> &a, const std::vector<T> &b, const std::string &path)
    {
        if (a.size() != b.size())
            return Note(path + ".size");
        for (size_t k = 0; k < a.size(); ++k)
            if (!Same(a[k], b[k], path + "[" + std::to_string(k) + "]"))
                return false;
        return true;
    }
    bool Same(const brain::Program &a, const brain::Program &b)
    {
        const std::string path = "program";
        return BRAIN_TEST_PLAIN(formatVersion) && BRAIN_TEST_BITS(tickRate) &&
               BRAIN_TEST_PLAIN(seed) && BRAIN_TEST_PLAIN(rig.rigexecFormatVersion) &&
               BRAIN_TEST_PLAIN(rig.registryAbiVersion) &&
               BRAIN_TEST_PLAIN(rig.tableHash) && BRAIN_TEST_PLAIN(entryMachine) &&
               BRAIN_TEST_PLAIN(manipReleaseBlendTicks) &&
               BRAIN_TEST_PLAIN(manipHeldSlot) && BRAIN_TEST_SAME(slots) &&
               BRAIN_TEST_SAME(sources) && BRAIN_TEST_SAME(channels) &&
               BRAIN_TEST_PLAIN(opNames) && BRAIN_TEST_SAME(ops) &&
               BRAIN_TEST_PLAIN(wires) && BRAIN_TEST_PLAIN(opStateWords) &&
               BRAIN_TEST_SAME(slotWrites) && BRAIN_TEST_SAME(machines) &&
               BRAIN_TEST_SAME(states) && BRAIN_TEST_SAME(transitions) &&
               BRAIN_TEST_SAME(outputs) && BRAIN_TEST_SAME(taps) &&
               BRAIN_TEST_SAME(sensors) && BRAIN_TEST_SAME(goals) &&
               BRAIN_TEST_PLAIN(manipCommit) && BRAIN_TEST_PLAIN(manipLayerInput) &&
               BRAIN_TEST_PLAIN(manipPauseWhileHeld) && BRAIN_TEST_BITS(innerRate) &&
               BRAIN_TEST_PLAIN(upAxis) && BRAIN_TEST_BITS(metersPerUnit) &&
               BRAIN_TEST_SAME(inertializers) && BRAIN_TEST_SAME(safeties) &&
               BRAIN_TEST_SAME(bridges);
    }
#undef BRAIN_TEST_PLAIN
#undef BRAIN_TEST_BITS
#undef BRAIN_TEST_SAME
};

/// True when every field of \p a equals the same field of \p b; otherwise
/// \p where (when non-null) names the first field that differs.
inline bool
ProgramsEqual(const brain::Program &a, const brain::Program &b,
              std::string *where = nullptr)
{
    Differ d;
    const bool same = d.Same(a, b);
    if (where)
        *where = d.where;
    return same;
}

} // namespace brainTest

#endif
