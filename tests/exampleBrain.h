#ifndef USDBRAIN_TESTS_EXAMPLE_BRAIN_H
#define USDBRAIN_TESTS_EXAMPLE_BRAIN_H

/// Shared by the end-to-end tests: a BrainDesc builder and the spec's
/// worked example, a player character that jumps and lands. Header-only.

#include "brainBinary/binary.h"
#include "brainCompile/compile.h"
#include "brainCompile/hostKinds.h"

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace e2e {

using namespace brain;

/// Builds a BrainDesc; every Add returns the new element's index.
struct DescBuilder {
    BrainDesc d;

    uint32_t
    Slot(const std::string &label, ValueType type,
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

    uint32_t
    Source(const std::string &label, SourceKind kind, int32_t priority)
    {
        SourceDesc s;
        s.label = label;
        s.kind = kind;
        s.priority = priority;
        d.sources.push_back(s);
        return uint32_t(d.sources.size() - 1);
    }

    uint32_t
    Channel(const std::string &label, ValueType type, uint32_t slot,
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

    uint32_t
    Node(const std::string &label, const std::string &op,
         std::initializer_list<DescRef> inputs = {})
    {
        NodeDesc n;
        n.label = label;
        n.op = op;
        n.inputs = inputs;
        d.nodes.push_back(n);
        return uint32_t(d.nodes.size() - 1);
    }

    uint32_t
    SlotWrite(DescRef source, uint32_t slot)
    {
        d.slotWrites.push_back({source, slot});
        return uint32_t(d.slotWrites.size() - 1);
    }

    /// The first top-level machine becomes the entry machine.
    uint32_t
    Machine(const std::string &label, uint32_t parentState = kNone)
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
    uint32_t
    State(const std::string &label, uint32_t machine)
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

    /// A transition that switches at once unless \p blendTime is given.
    uint32_t
    Transition(const std::string &label, uint32_t from, uint32_t to,
               DescRef guard = DescRef(), double blendTime = 0)
    {
        TransitionDesc t;
        t.label = label;
        t.from = from;
        t.to = to;
        t.guard = guard;
        t.blendTime = blendTime;
        d.transitions.push_back(t);
        return uint32_t(d.transitions.size() - 1);
    }

    uint32_t
    Output(const OutputDesc &o)
    {
        d.outputs.push_back(o);
        return uint32_t(d.outputs.size() - 1);
    }

    uint32_t
    RigBinding(const std::string &label, DescRef source, uint32_t rigInput,
               uint8_t hostKind)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::RigBinding;
        o.source = source;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        return Output(o);
    }

    uint32_t
    LayerDrive(const std::string &label, uint32_t rigInput, uint8_t hostKind,
               double value, double fadeTime)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::LayerDrive;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        o.value = value;
        o.fadeTime = fadeTime;
        return Output(o);
    }

    uint32_t
    Event(const std::string &label, DescRef trigger,
          std::vector<uint32_t> payloadSlots = {})
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Event;
        o.trigger = trigger;
        o.payloadSlots = std::move(payloadSlots);
        return Output(o);
    }

    uint32_t
    Locomotion(const std::string &label, DescRef move)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Locomotion;
        o.move = move;
        return Output(o);
    }

    uint32_t
    Tap(const std::string &label, uint32_t rigOpOutput, ValueType type,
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

    uint32_t
    Sensor(const std::string &label, uint32_t resultSlot, double rate)
    {
        SensorDesc s;
        s.label = label;
        s.resultSlot = resultSlot;
        s.rate = rate;
        d.sensors.push_back(s);
        return uint32_t(d.sensors.size() - 1);
    }

    uint32_t
    Goal(const std::string &label, DescRef score, uint32_t enterState,
         double commitTime = 0)
    {
        GoalDesc g;
        g.label = label;
        g.score = score;
        g.enterState = enterState;
        g.commitTime = commitTime;
        d.goals.push_back(g);
        return uint32_t(d.goals.size() - 1);
    }
};

inline void
PrintDiagnostics(const std::vector<Diagnostic> &diagnostics)
{
    for (const Diagnostic &g : diagnostics)
        std::printf("    %s [%s] %s\n",
                    g.severity == Diagnostic::Severity::Error ? "error"
                                                              : "warning",
                    g.code.c_str(), g.message.c_str());
}

/// True when \p diagnostics holds one of \p severity with \p code.
inline bool
HasDiagnostic(const std::vector<Diagnostic> &diagnostics,
              Diagnostic::Severity severity, const std::string &code)
{
    for (const Diagnostic &g : diagnostics)
        if (g.severity == severity && g.code == code)
            return true;
    return false;
}

/// Compiles \p desc; null, with the diagnostics printed, when it fails.
inline std::shared_ptr<const Program>
CompileDesc(const BrainDesc &desc,
            std::vector<Diagnostic> *diagnostics = nullptr)
{
    std::vector<Diagnostic> local;
    auto program = std::make_shared<Program>();
    const bool ok = Compile(desc, program.get(), &local);
    if (diagnostics)
        *diagnostics = local;
    if (!ok) {
        std::printf("compile of '%s' failed:\n", desc.label.c_str());
        PrintDiagnostics(local);
        return nullptr;
    }
    return program;
}

/// Indices of the example brain's parts, as BuildExampleBrain made them.
struct ExampleBrain {
    BrainDesc desc;

    uint32_t player = 0, ai = 0; // sources
    // Slots.
    uint32_t move = 0, jump = 0, footL = 0, footR = 0, verticalSpeed = 0,
             contactPos = 0;
    // Channels.
    uint32_t chMove = 0, chJump = 0, chVerticalSpeed = 0;
    // Taps.
    uint32_t tapFootL = 0, tapFootR = 0, tapContactPos = 0;
    // Outputs.
    uint32_t crouch = 0, plant = 0, locomotion = 0, landedEvent = 0;
    uint32_t machine = 0;
    uint32_t ground = 0, jumpState = 0, land = 0; // states
    uint32_t toJump = 0, toLand = 0, toGround = 0; // transitions

    // Rig host inputs the example writes.
    static constexpr uint32_t kCrouchInput = 0; // crouch layer weight, double
    static constexpr uint32_t kFootGoalInput = 1; // left foot IK goal, vec3d
    static constexpr uint32_t kRigInputCount = 4;
    static constexpr uint32_t kRigOpOutputCount = 3;
};

/// The spec's jump/land example: Move and Jump channels, foot contact
/// taps, Falling and Landed logic, a Ground -> Jump -> Land -> Ground
/// machine, a crouch layer and a foot plant on Land, capsule locomotion.
/// Three additions let a test drive and observe all of it: a float In
/// channel VerticalSpeed that writes the verticalSpeed slot (the spec
/// leaves the slot to a rig tap), a tap that fills the contact position
/// PlantFootL writes, and a Landed event carrying that position.
inline ExampleBrain
BuildExampleBrain()
{
    ExampleBrain e;
    DescBuilder b;
    b.d.label = "Hero";
    b.d.tickRate = 60;
    b.d.seed = 42;
    b.d.rig.rigexecFormatVersion = 3;
    b.d.rig.registryAbiVersion = 7;
    b.d.rig.tableHash = 0x1234abcdull;
    b.d.rigInputCount = ExampleBrain::kRigInputCount;
    b.d.rigOpOutputCount = ExampleBrain::kRigOpOutputCount;

    e.player = b.Source("Player", SourceKind::Player, 10);
    e.ai = b.Source("Ai", SourceKind::Ai, 0);

    e.move = b.Slot("move", ValueType::Float2);
    e.jump = b.Slot("jump", ValueType::Bool);
    e.footL = b.Slot("footL:contact", ValueType::Bool);
    e.footR = b.Slot("footR:contact", ValueType::Bool);
    e.verticalSpeed = b.Slot("verticalSpeed", ValueType::Float);
    e.contactPos = b.Slot("footL:contactPos", ValueType::Float3);

    e.chMove = b.Channel("Move", ValueType::Float2, e.move);
    b.d.channels[e.chMove].semantic = ChannelSemantic::Move;
    b.d.channels[e.chMove].hasRange = true;
    b.d.channels[e.chMove].rangeMin = -1;
    b.d.channels[e.chMove].rangeMax = 1;
    e.chJump = b.Channel("Jump", ValueType::Event, e.jump);
    b.d.channels[e.chJump].semantic = ChannelSemantic::Action;
    e.chVerticalSpeed =
        b.Channel("VerticalSpeed", ValueType::Float, e.verticalSpeed);

    e.tapFootL = b.Tap("FootContactL", 0, ValueType::Bool, e.footL);
    e.tapFootR = b.Tap("FootContactR", 1, ValueType::Bool, e.footR);
    e.tapContactPos =
        b.Tap("FootContactPosL", 2, ValueType::Float3, e.contactPos);

    const uint32_t falling =
        b.Node("Falling", "compare.less",
               {DescRef::Slot(e.verticalSpeed), DescRef::Const(Value::Float(0))});
    const uint32_t landed =
        b.Node("Landed", "bool.and",
               {DescRef::Slot(e.footL), DescRef::Node(falling, 0)});

    e.crouch = b.LayerDrive("CrouchLayer", ExampleBrain::kCrouchInput,
                            kHostKindDouble, 0.6, 0.08);
    e.plant = b.RigBinding("PlantFootL", DescRef::Slot(e.contactPos),
                           ExampleBrain::kFootGoalInput, kHostKindVec3d);
    b.d.outputs[e.plant].targetKind = TargetKind::IkGoal;
    b.d.outputs[e.plant].space = Space::World;
    e.locomotion = b.Locomotion("Move", DescRef::Slot(e.move));
    b.d.outputs[e.locomotion].mode = LocomotionMode::Capsule;
    e.landedEvent = b.Event("Landed", DescRef::Node(landed, 0),
                            {e.contactPos, e.verticalSpeed});

    e.machine = b.Machine("Main");
    e.ground = b.State("Ground", e.machine);
    e.jumpState = b.State("Jump", e.machine);
    e.land = b.State("Land", e.machine);
    b.d.states[e.jumpState].minDuration = 0.15;
    b.d.states[e.land].onEnter = {e.crouch, e.plant};

    e.toJump = b.Transition("ToJump", e.ground, e.jumpState,
                            DescRef::Slot(e.jump), 0.1);
    b.d.transitions[e.toJump].mode = BlendMode::Inertialize;
    e.toLand = b.Transition("ToLand", e.jumpState, e.land,
                            DescRef::Node(landed, 0), 0.2);
    e.toGround = b.Transition("ToGround", e.land, e.ground, DescRef(), 0.25);

    e.desc = b.d;
    return e;
}

} // namespace e2e

#endif
