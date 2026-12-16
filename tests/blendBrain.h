#ifndef USDBRAIN_TESTS_BLEND_BRAIN_H
#define USDBRAIN_TESTS_BLEND_BRAIN_H

/// Shared by the end-to-end tests: a second brain that uses what format 2
/// added, and the script the golden run feeds it. A locomotion machine
/// (Idle, Move, Dash) plays clips through layer drives: an idle clip, a
/// walk and a run in one sync group cross-faded by speed, a blend space
/// with a float2 parameter, and a dash that plays once at a rate from a
/// slot. Dash is entered and left by inertialize transitions bound to two
/// inertializers, and the brain reports releases with a commit mode. A
/// HardwareBridge of two joints behind a Safety makes it a robot's brain
/// as well: its targets are the values the brain writes to two rig
/// inputs. Header-only.

#include "e2eSupport.h"
#include "exampleBrain.h"

#include <cstdint>
#include <vector>

namespace e2e {

struct BlendBrain {
    BrainDesc desc;

    uint32_t player = 0;
    uint32_t chSpeed = 0, chDir = 0, chDash = 0, chRate = 0;
    uint32_t idleClip = 0, walk = 0, run = 0, space = 0, dash = 0, lean = 0;
    uint32_t machine = 0, idle = 0, move = 0, dashState = 0;

    // Rig host inputs.
    enum : uint32_t {
        kIdleTime = 0,
        kIdleWeight = 1,
        kWalkLayer = 2,
        kWalkTime = 3,
        kWalkWeight = 4,
        kRunTime = 5,
        kRunWeight = 6,
        kSpaceTime = 7,
        kSpaceWeight = 8,
        kSpaceParamX = 9,
        kSpaceParamY = 10,
        kDashTime = 11,
        kDashWeight = 12,
        kBodyTrigger = 13,
        kBodyDuration = 14,
        kFaceTrigger = 15,
        kFaceDuration = 16,
        kLean = 17,
        kFree = 18, // nothing of the brain writes it
        kRigInputCount = 20,
    };
};

inline BlendBrain
BuildBlendBrain()
{
    BlendBrain e;
    DescBuilder b;
    b.d.label = "Runner";
    b.d.tickRate = 30;
    b.d.seed = 7;
    b.d.rig.rigexecFormatVersion = 3;
    b.d.rig.registryAbiVersion = 7;
    b.d.rig.tableHash = 0xb1e2dull;
    b.d.rigInputCount = BlendBrain::kRigInputCount;
    b.d.manipCommit = ManipCommit::Animation;
    b.d.manipReleaseBlend = 0.1;

    e.player = b.Source("Player", SourceKind::Player, 10);
    const uint32_t speed = b.Slot("speed", ValueType::Float);
    const uint32_t dir = b.Slot("dir", ValueType::Float2);
    const uint32_t dashing = b.Slot("dash", ValueType::Bool);
    const uint32_t rate = b.Slot("dashRate", ValueType::Float);
    e.chSpeed = b.Channel("Speed", ValueType::Float, speed);
    b.d.channels[e.chSpeed].hasRange = true;
    b.d.channels[e.chSpeed].rangeMin = 0;
    b.d.channels[e.chSpeed].rangeMax = 1;
    e.chDir = b.Channel("Dir", ValueType::Float2, dir);
    e.chDash = b.Channel("Dash", ValueType::Event, dashing);
    e.chRate = b.Channel("DashRate", ValueType::Float, rate);
    b.d.channels[e.chRate].hasDefault = true;
    b.d.channels[e.chRate].defaultValue = Value::Float(1);

    const uint32_t moving =
        b.Node("Moving", "compare.greater",
               {DescRef::Slot(speed), DescRef::Const(Value::Float(0.1f))});
    const uint32_t still = b.Node("Still", "bool.not", {DescRef::Node(moving)});
    const uint32_t slow =
        b.Node("Slow", "math.sub",
               {DescRef::Const(Value::Float(1)), DescRef::Slot(speed)});
    const uint32_t stride =
        b.Node("Stride", "math.add",
               {DescRef::Const(Value::Float(0.5f)), DescRef::Slot(speed)});

    const auto clip = [&](const std::string &label, uint32_t timeInput,
                          uint32_t weightInput, double length, double fade) {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::LayerDrive;
        o.clipTimeInput = timeInput;
        o.clipTimeHostKind = kHostKindDouble;
        o.clipWeightInput = weightInput;
        o.clipWeightHostKind = kHostKindFloat;
        o.clipLength = length;
        o.fadeTime = fade;
        return o;
    };
    OutputDesc o = clip("IdleClip", BlendBrain::kIdleTime,
                        BlendBrain::kIdleWeight, 2.5, 0.1);
    o.loop = LoopMode::PingPong;
    e.idleClip = b.Output(o);

    o = clip("Walk", BlendBrain::kWalkTime, BlendBrain::kWalkWeight, 1.1, 0.1);
    o.rigInput = BlendBrain::kWalkLayer; // its layer as well as its clip
    o.hostKind = kHostKindDouble;
    o.source = DescRef::Node(slow);
    o.rate = DescRef::Node(stride);
    o.syncGroup = "loco";
    e.walk = b.Output(o);

    o = clip("Run", BlendBrain::kRunTime, BlendBrain::kRunWeight, 0.7, 0.1);
    o.clipTimeHostKind = kHostKindFloat;
    o.source = DescRef::Slot(speed);
    o.rateValue = 1.25;
    o.syncGroup = "loco";
    e.run = b.Output(o);

    o = clip("Strafe", BlendBrain::kSpaceTime, BlendBrain::kSpaceWeight, 0.9, 0);
    o.value = 0.5;
    o.param = DescRef::Slot(dir);
    o.clipParamInput = BlendBrain::kSpaceParamX;
    o.clipParamHostKind = kHostKindFloat;
    o.clipParamInputY = BlendBrain::kSpaceParamY;
    o.clipParamYHostKind = kHostKindDouble;
    o.syncGroup = "loco";
    o.syncRole = SyncRole::Follower;
    e.space = b.Output(o);

    o = clip("DashClip", BlendBrain::kDashTime, BlendBrain::kDashWeight, 0.4, 0);
    o.loop = LoopMode::Once;
    o.rate = DescRef::Slot(rate);
    e.dash = b.Output(o);

    e.lean = b.RigBinding("Lean", DescRef::Slot(speed), BlendBrain::kLean,
                          kHostKindDouble);
    b.d.outputs[e.lean].smoothing = 0.2;

    InertializeDesc body;
    body.label = "Body";
    body.triggerInput = BlendBrain::kBodyTrigger;
    body.triggerHostKind = kHostKindInt;
    body.durationInput = BlendBrain::kBodyDuration;
    body.durationHostKind = kHostKindDouble;
    b.d.inertializers.push_back(body);
    InertializeDesc face;
    face.label = "Face";
    face.triggerInput = BlendBrain::kFaceTrigger;
    face.triggerHostKind = kHostKindInt;
    face.durationInput = BlendBrain::kFaceDuration;
    face.durationHostKind = kHostKindFloat;
    b.d.inertializers.push_back(face);

    e.machine = b.Machine("Loco");
    e.idle = b.State("Idle", e.machine);
    e.move = b.State("Move", e.machine);
    e.dashState = b.State("Dash", e.machine);
    b.d.states[e.dashState].minDuration = 0.3;
    b.d.states[e.idle].onEnter = {e.idleClip};
    b.d.states[e.move].onEnter = {e.walk, e.run, e.space};
    b.d.states[e.dashState].onEnter = {e.dash};

    b.Transition("Start", e.idle, e.move, DescRef::Node(moving), 0.2);
    b.Transition("Stop", e.move, e.idle, DescRef::Node(still), 0.25);
    // Into the dash: every inertializer of the brain (none named).
    uint32_t t = b.Transition("ToDash", e.move, e.dashState,
                              DescRef::Slot(dashing), 0.15);
    b.d.transitions[t].mode = BlendMode::Inertialize;
    // Out of it: the body alone.
    t = b.Transition("FromDash", e.dashState, e.move, DescRef(), 0.1);
    b.d.transitions[t].mode = BlendMode::Inertialize;
    b.d.transitions[t].inertializers = {0};

    // The robot path: the lean binding and the walk layer's weight as two
    // joints, behind a Safety.
    SafetyDesc safety;
    safety.label = "Safety";
    safety.guards = {e.lean};
    safety.maxVelocity = 1.5;
    safety.lowerLimits = {-0.5, 0.0};
    safety.upperLimits = {0.75, 1.0};
    safety.watchdog = 0.1;
    safety.onTrip = OnTrip::Damp;
    b.d.safeties.push_back(safety);
    BridgeDesc bridge;
    bridge.label = "Arm";
    bridge.kind = BridgeKind::Custom;
    bridge.safety = 0;
    bridge.rate = 500;
    BridgeJointDef joint;
    joint.source = JointSource::RigInput;
    joint.index = BlendBrain::kLean;
    joint.hardwareJoint = "lean_joint";
    bridge.joints.push_back(joint);
    joint.index = BlendBrain::kWalkLayer;
    joint.hardwareJoint = "walk_joint";
    bridge.joints.push_back(joint);
    b.d.bridges.push_back(bridge);
    b.d.innerRate = 500;

    e.desc = b.d;
    return e;
}

/// One tick of scripted input for the blend brain; every draw is made
/// whether or not it is used.
inline void
BlendFeed(const BlendBrain &e, Runner *runner, Xorshift *rng,
          std::vector<uint32_t> *dragTicks)
{
    const bool hold = !rng->OneIn(3);
    const uint32_t phase = uint32_t(runner->GetTick() / 40) % 3;
    const float speedDraw = rng->Unit();
    const float speed =
        phase == 0 ? 0.0f : phase == 1 ? 0.3f + 0.2f * speedDraw : 0.8f;
    const float dirX = rng->Unit();
    const float dirY = rng->Unit();
    const bool dash = rng->OneIn(25);
    const bool pushRate = rng->OneIn(2);
    const float dashRate = rng->Unit(3);

    if (hold)
        CHECK(runner->Push(e.chSpeed, e.player, Value::Float(speed)));
    CHECK(runner->Push(e.chDir, e.player, Value::Float2(dirX, dirY)));
    if (dash)
        CHECK(runner->Push(e.chDash, e.player, Value::Event(true)));
    if (pushRate)
        CHECK(runner->Push(e.chRate, e.player, Value::Float(dashRate)));

    // Drags on a clip's time (scrubbing), a clip's weight, the smoothed
    // binding and an input nothing writes.
    const uint32_t inputs[] = {BlendBrain::kWalkTime, BlendBrain::kRunWeight,
                               BlendBrain::kLean, BlendBrain::kFree};
    for (size_t k = 0; k < 4; ++k) {
        const bool start = rng->OneIn(60);
        const uint32_t length = 1 + uint32_t(rng->Next() % 6);
        const Value value = Value::Float(rng->Unit());
        uint32_t &left = (*dragTicks)[k];
        if (left > 0) {
            if (--left == 0)
                CHECK(runner->Drag(inputs[k], Value(), false));
            else
                CHECK(runner->Drag(inputs[k], value, true));
        } else if (start) {
            left = length;
            CHECK(runner->Drag(inputs[k], value, true));
        }
    }
}

} // namespace e2e

#endif
