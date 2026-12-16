// What format 2 added to the compiler: clip drives, sync groups,
// inertializers, the manip commit, Safety and HardwareBridge. One case per
// rule: what a clean description compiles to, then each error and warning.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"

#include <cmath>
#include <limits>

using namespace braintest;

namespace {

const Diagnostic::Severity kError = Diagnostic::Severity::Error;
const Diagnostic::Severity kWarning = Diagnostic::Severity::Warning;

/// A valid brain with one of everything format 2 added.
struct Base : Builder {
    uint32_t speed, dir, flag, walk, run, bind, main, idle, moving, toMove;
    Base()
    {
        d.tickRate = 60;
        d.rigInputCount = 32;
        d.rigOpOutputCount = 4;
        d.rigJointCount = 8;
        speed = Slot("speed", ValueType::Float);
        dir = Slot("dir", ValueType::Float2);
        flag = Slot("flag", ValueType::Bool);
        SlotWrite(DescRef::Const(Value::Float(1)), speed);
        SlotWrite(DescRef::Const(Value::Float2(1, 0)), dir);
        SlotWrite(DescRef::Const(Value::Bool(true)), flag);

        OutputDesc o;
        o.label = "Walk";
        o.kind = OutputKind::LayerDrive;
        o.rigInput = 1;
        o.hostKind = kHostKindDouble;
        o.clipTimeInput = 2;
        o.clipTimeHostKind = kHostKindDouble;
        o.clipWeightInput = 3;
        o.clipWeightHostKind = kHostKindFloat;
        o.clipParamInput = 4;
        o.clipParamHostKind = kHostKindFloat;
        o.clipParamInputY = 5;
        o.clipParamYHostKind = kHostKindDouble;
        o.clipLength = 1.25;
        o.rate = DescRef::Slot(speed);
        o.rateValue = 3;
        o.param = DescRef::Slot(dir);
        o.loop = LoopMode::PingPong;
        o.syncGroup = "loco";
        o.syncRole = SyncRole::Leader;
        walk = Output(o);
        OutputDesc r;
        r.label = "Run";
        r.kind = OutputKind::LayerDrive;
        r.clipTimeInput = 6; // a clip and no layer
        r.clipTimeHostKind = kHostKindFloat;
        r.clipLength = 0.5;
        r.syncGroup = "arms";
        run = Output(r);
        bind = RigBinding("Elbow", DescRef::Slot(speed), 7, kHostKindDouble);

        InertializeDesc body;
        body.label = "Body";
        body.triggerInput = 10;
        body.triggerHostKind = kHostKindInt;
        body.durationInput = 11;
        body.durationHostKind = kHostKindDouble;
        d.inertializers.push_back(body);
        InertializeDesc face = body;
        face.label = "Face";
        face.triggerInput = 12;
        face.durationInput = 13;
        face.durationHostKind = kHostKindFloat;
        d.inertializers.push_back(face);

        main = Machine("Main");
        idle = State("Idle", main);
        moving = State("Moving", main);
        toMove = Transition("ToMove", idle, moving, DescRef::Slot(flag));
        d.transitions[toMove].mode = BlendMode::Inertialize;
        d.transitions[toMove].blendTime = 0.1;

        d.manipCommit = ManipCommit::Layer;
        d.manipLayerInput = 1;
        d.manipPauseWhileHeld = true;
        d.innerRate = 500;
        d.upAxis = UpAxis::Z;
        d.metersPerUnit = 1.0;

        SafetyDesc s;
        s.label = "Safety";
        s.guards = {bind};
        s.maxVelocity = 1.2;
        s.maxTorque = 30;
        s.lowerLimits = {-1, -2};
        s.upperLimits = {1, 0.5};
        s.watchdog = 0.05;
        s.estop = true;
        s.onTrip = OnTrip::Damp;
        d.safeties.push_back(s);
        BridgeDesc bridge;
        bridge.label = "Ros2";
        bridge.kind = BridgeKind::Custom;
        bridge.safety = 0;
        bridge.rate = 500;
        BridgeJointDef j;
        j.source = JointSource::PoseMatrix;
        j.index = 3;
        j.parent = 2;
        j.rigJoint = "/G1/Rig/LHip_jnt";
        j.hardwareJoint = "left_hip_pitch_joint";
        bridge.joints.push_back(j);
        j = BridgeJointDef();
        j.source = JointSource::RigInput;
        j.index = 7;
        j.hardwareJoint = "left_knee_joint";
        bridge.joints.push_back(j);
        d.bridges.push_back(bridge);
    }
};

void
TestClean()
{
    Base b;
    Program p;
    std::vector<Diagnostic> diags;
    CHECK(EXPECT_OK(b.d, &p, &diags));
    if (!diags.empty())
        PrintDiagnostics(diags);
    CHECK(diags.empty());

    const OutputDef &walk = p.outputs[b.walk];
    CHECK(walk.rigInput == 1 && walk.hostKind == kHostKindDouble);
    CHECK(walk.clipTimeInput == 2 && walk.clipTimeHostKind == kHostKindDouble);
    CHECK(walk.clipWeightInput == 3 && walk.clipWeightHostKind == kHostKindFloat);
    CHECK(walk.clipParamInput == 4 && walk.clipParamInputY == 5);
    CHECK(walk.clipParamHostKind == kHostKindFloat &&
          walk.clipParamYHostKind == kHostKindDouble);
    CHECK(walk.clipLength == 1.25);
    CHECK(walk.rate.kind == RefKind::Slot && walk.rate.index == b.speed);
    CHECK(walk.rateValue == 3.0f);
    CHECK(walk.param.kind == RefKind::Slot && walk.param.index == b.dir);
    CHECK(walk.loop == LoopMode::PingPong && walk.syncRole == SyncRole::Leader);
    // Sync groups are numbered in order of first appearance.
    CHECK(walk.syncGroup == 0 && p.outputs[b.run].syncGroup == 1);
    const OutputDef &run = p.outputs[b.run];
    CHECK(run.rigInput == kNone && run.clipTimeInput == 6 &&
          run.clipWeightInput == kNone && run.rate.kind == RefKind::None &&
          run.rateValue == 1.0f && run.loop == LoopMode::Loop);
    // The binding carries no clip fields.
    const OutputDef &bind = p.outputs[b.bind];
    CHECK(bind.clipTimeInput == kNone && bind.clipLength == 0 &&
          bind.syncGroup == kNone);

    CHECK(p.inertializers.size() == 2);
    CHECK(p.inertializers[0].label == "Body" &&
          p.inertializers[0].triggerInput == 10 &&
          p.inertializers[0].triggerHostKind == kHostKindInt &&
          p.inertializers[0].durationInput == 11 &&
          p.inertializers[0].durationHostKind == kHostKindDouble);
    CHECK(p.inertializers[1].durationHostKind == kHostKindFloat);
    // An inertialize transition that names none pulses every inertializer.
    CHECK(p.transitions[b.toMove].inertializers == std::vector<uint32_t>({0, 1}));
    CHECK(p.transitions[b.toMove].blendTicks == 6);

    CHECK(p.manipCommit == ManipCommit::Layer && p.manipLayerInput == 1 &&
          p.manipPauseWhileHeld);
    CHECK(p.innerRate == 500);
    CHECK(p.upAxis == UpAxis::Z && p.metersPerUnit == 1.0);
    { // a description that sets neither keeps USD's fallbacks
        const BrainDesc fresh;
        CHECK(fresh.upAxis == UpAxis::Y && fresh.metersPerUnit == 0.01);
    }

    CHECK(p.safeties.size() == 1 && p.bridges.size() == 1);
    const SafetyDef &s = p.safeties[0];
    CHECK(s.label == "Safety" && s.guards == std::vector<uint32_t>({b.bind}));
    CHECK(s.maxVelocity == 1.2 && s.maxTorque == 30 && s.watchdog == 0.05);
    CHECK(s.lowerLimits == std::vector<double>({-1, -2}) &&
          s.upperLimits == std::vector<double>({1, 0.5}));
    CHECK(s.estop && s.onTrip == OnTrip::Damp);
    const HardwareBridgeDef &br = p.bridges[0];
    CHECK(br.label == "Ros2" && br.kind == BridgeKind::Custom &&
          br.safety == 0 && br.rate == 500 && br.joints.size() == 2);
    CHECK(br.joints[0].source == JointSource::PoseMatrix &&
          br.joints[0].index == 3 && br.joints[0].parent == 2 &&
          br.joints[0].rigJoint == "/G1/Rig/LHip_jnt" &&
          br.joints[0].hardwareJoint == "left_hip_pitch_joint");
    CHECK(br.joints[1].source == JointSource::RigInput && br.joints[1].index == 7);

    // A transition may name its inertializers; duplicates and order fold.
    {
        Base c;
        c.d.transitions[c.toMove].inertializers = {1, 1};
        Program q;
        CHECK(EXPECT_OK(c.d, &q));
        CHECK(q.transitions[c.toMove].inertializers == std::vector<uint32_t>({1}));
        c.d.transitions[c.toMove].inertializers = {1, 0, 1};
        CHECK(EXPECT_OK(c.d, &q));
        CHECK(q.transitions[c.toMove].inertializers ==
              std::vector<uint32_t>({0, 1}));
    }
    // A float param takes one parameter input.
    {
        Base c;
        c.d.outputs[c.walk].param = DescRef::Slot(c.speed);
        c.d.outputs[c.walk].clipParamInputY = kNone;
        Program q;
        CHECK(EXPECT_OK(c.d, &q));
        CHECK(q.outputs[c.walk].clipParamInput == 4 &&
              q.outputs[c.walk].clipParamInputY == kNone);
    }
    // The longest clip that fits: kMaxClipTicks ticks.
    {
        Base c;
        c.d.outputs[c.walk].clipLength = double(kMaxClipTicks) / 60;
        CHECK(EXPECT_OK(c.d, nullptr));
    }
}

void
TestClipErrors()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (double length : {0.0, -1.0, nan, std::numeric_limits<double>::infinity()}) {
        Base b;
        b.d.outputs[b.walk].clipLength = length;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Walk'", "clip length"));
    }
    { // over kMaxClipTicks ticks
        Base b;
        b.d.outputs[b.walk].clipLength = double(kMaxClipTicks) / 60 + 1;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Walk'", "is over"));
    }
    { // under half a clip unit
        Base b;
        b.d.outputs[b.walk].clipLength = 1e-13;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Walk'", "too short"));
    }
    { // input indices
        Base b;
        b.d.outputs[b.walk].clipTimeInput = 32;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "output 'Walk'", "clip time input 32"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipWeightInput = 99;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "clip weight input 99"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipParamInputY = 99;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "second clip parameter input 99"));
    }
    { // host kinds
        Base b;
        b.d.outputs[b.walk].clipTimeHostKind = kHostKindInt;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "clip time input of kind int",
                           "double or float"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipWeightHostKind = kHostKindVec3d;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "clip weight input of kind"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipParamHostKind = kHostKindBool;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "clip parameter input of kind"));
    }
    { // rate and param types
        Base b;
        b.d.outputs[b.walk].rate = DescRef::Slot(b.flag);
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "rate of output 'Walk'", "bool"));
    }
    {
        Base b;
        b.d.outputs[b.walk].rateValue = nan;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Walk'", "rate"));
    }
    {
        Base b;
        b.d.outputs[b.walk].param = DescRef::Slot(b.flag);
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "param of output 'Walk'",
                           "float or float2"));
    }
    { // a float2 param with one input, a float with two, a param with none
        Base b;
        b.d.outputs[b.walk].clipParamInputY = kNone;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "param of output 'Walk'",
                           "float2", "two clip parameter inputs"));
    }
    {
        Base b;
        b.d.outputs[b.walk].param = DescRef::Slot(b.speed);
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "takes one clip parameter input",
                           "2 named"));
    }
    {
        Base b;
        b.d.outputs[b.walk].param = DescRef();
        CHECK(EXPECT_ERROR(b.d, "bad-value", "names a clip parameter input",
                           "no param"));
    }
    { // enums
        Base b;
        b.d.outputs[b.walk].loop = LoopMode(3);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "unknown loop mode"));
    }
    {
        Base b;
        b.d.outputs[b.walk].syncRole = SyncRole(7);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "unknown sync role"));
    }
    { // once in a sync group
        Base b;
        b.d.outputs[b.walk].loop = LoopMode::Once;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "plays once", "sync group 'loco'"));
        b.d.outputs[b.walk].syncGroup.clear();
        CHECK(EXPECT_OK(b.d, nullptr));
    }
    { // clip properties without a clip, on a layer drive and on a binding
        Base b;
        b.d.outputs[b.walk].clipTimeInput = kNone;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Walk'",
                           "sets clip properties"));
    }
    {
        Base b;
        b.d.outputs[b.bind].syncGroup = "loco";
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Elbow'",
                           "sets clip properties"));
    }
    {
        Base b;
        b.d.outputs[b.bind].clipLength = 2;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "output 'Elbow'",
                           "sets clip properties"));
    }
    { // a layer drive with neither layer nor clip
        Base b;
        b.d.outputs[b.run].clipTimeInput = kNone;
        b.d.outputs[b.run].clipLength = 0;
        b.d.outputs[b.run].syncGroup.clear();
        CHECK(EXPECT_ERROR(b.d, "bad-index", "output 'Run'", "rig input none"));
    }
    // One writer per clip input.
    {
        Base b;
        b.d.outputs[b.bind].rigInput = 2; // Walk's clip time
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "output 'Elbow'",
                           "rig input 2", "a clip input of output 'Walk'"));
    }
    {
        Base b;
        b.d.outputs[b.run].clipTimeInput = 3; // Walk's clip weight
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "rig input 3",
                           "output 'Walk'", "output 'Run'"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipWeightInput = 1; // its own layer
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "rig input 1"));
    }
    {
        Base b;
        b.d.outputs[b.walk].clipWeightInput = 2; // its own clip time
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "rig input 2"));
    }
}

void
TestInertializeErrors()
{
    {
        Base b;
        b.d.inertializers[0].triggerHostKind = kHostKindFloat;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "inertializer 'Body'",
                           "trigger input of kind float", "must be int"));
    }
    {
        Base b;
        b.d.inertializers[1].durationHostKind = kHostKindInt;
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "inertializer 'Face'",
                           "duration input of kind int"));
    }
    {
        Base b;
        b.d.inertializers[0].triggerInput = kNone;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "inertializer 'Body'",
                           "trigger input none"));
    }
    {
        Base b;
        b.d.inertializers[0].durationInput = 32;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "duration input 32"));
    }
    { // inputs shared with one another, with a clip, with a binding
        Base b;
        b.d.inertializers[1].triggerInput = 10;
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "rig input 10",
                           "inertializer 'Body'", "inertializer 'Face'"));
    }
    {
        Base b;
        b.d.inertializers[0].durationInput = 2;
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "rig input 2",
                           "output 'Walk'", "inertializer 'Body'"));
    }
    {
        Base b;
        b.d.outputs[b.bind].rigInput = 11;
        CHECK(EXPECT_ERROR(b.d, "shared-rig-input", "output 'Elbow'",
                           "inertializer 'Body'"));
    }
    { // a transition naming one that does not exist
        Base b;
        b.d.transitions[b.toMove].inertializers = {0, 2};
        CHECK(EXPECT_ERROR(b.d, "bad-index", "transition 'ToMove'",
                           "inertializer 2"));
    }
    { // or naming any while it cross-fades
        Base b;
        b.d.transitions[b.toMove].mode = BlendMode::Crossfade;
        b.d.transitions[b.toMove].inertializers = {0};
        CHECK(EXPECT_ERROR(b.d, "bad-value", "transition 'ToMove'",
                           "not inertialize"));
    }
    { // inertialize with nothing to pulse: a warning, and an instant switch
        Base b;
        b.d.inertializers.clear();
        Program p;
        std::vector<Diagnostic> diags;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "no-inertializer", {"transition 'ToMove'"}));
        CHECK(Count(diags, kWarning) == 1);
        CHECK(p.transitions[b.toMove].inertializers.empty());
    }
}

void
TestManipErrors()
{
    {
        Base b;
        b.d.manipLayerInput = kNone;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "'layer'", "no manip layer"));
    }
    {
        Base b;
        b.d.manipLayerInput = 40;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "manip layer input 40"));
    }
    {
        Base b;
        b.d.manipCommit = ManipCommit(9);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "unknown manip commit"));
    }
    { // a layer named with another commit is dropped, with a warning
        Base b;
        b.d.manipCommit = ManipCommit::Animation;
        Program p;
        std::vector<Diagnostic> diags;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "unused-manip-layer"));
        CHECK(p.manipCommit == ManipCommit::Animation &&
              p.manipLayerInput == kNone);
    }
    for (double rate : {-1.0, 100001.0, std::numeric_limits<double>::quiet_NaN()}) {
        Base b;
        b.d.innerRate = rate;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "inner rate"));
    }
    for (double mpu : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()}) {
        Base b;
        b.d.metersPerUnit = mpu;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "metersPerUnit"));
    }
    {
        Base b;
        b.d.upAxis = UpAxis(2);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "up axis"));
    }
}

void
TestRobotErrors()
{
    { // the spec's rule: a bridge without a Safety does not compile
        Base b;
        b.d.bridges[0].safety = kNone;
        CHECK(EXPECT_ERROR(b.d, "bridge-without-safety", "bridge 'Ros2'",
                           "names no safety"));
    }
    {
        Base b;
        b.d.safeties.clear(); // the index now points at nothing
        CHECK(EXPECT_ERROR(b.d, "bad-index", "bridge 'Ros2'", "safety 0"));
    }
    { // guards
        Base b;
        b.d.safeties[0].guards = {99};
        CHECK(EXPECT_ERROR(b.d, "bad-index", "safety 'Safety'", "guards output 99"));
    }
    {
        Base b;
        b.d.safeties[0].guards = {b.walk};
        CHECK(EXPECT_ERROR(b.d, "type-mismatch", "safety 'Safety'",
                           "output 'Walk'", "not a rig binding"));
    }
    // Numbers.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (double v : {0.0, -1.0, nan}) {
        Base b;
        b.d.safeties[0].maxVelocity = v;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "safety 'Safety'", "max velocity"));
        Base c;
        c.d.safeties[0].watchdog = v;
        CHECK(EXPECT_ERROR(c.d, "bad-value", "safety 'Safety'", "watchdog"));
        Base e;
        e.d.bridges[0].rate = v;
        CHECK(EXPECT_ERROR(e.d, "bad-value", "bridge 'Ros2'", "rate"));
    }
    for (double v : {-0.5, nan}) {
        Base b;
        b.d.safeties[0].maxTorque = v;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "max torque"));
    }
    {
        Base b;
        b.d.safeties[0].maxTorque = 0; // not checked: fine
        CHECK(EXPECT_OK(b.d, nullptr));
    }
    {
        Base b;
        b.d.safeties[0].onTrip = OnTrip(3);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "unknown onTrip"));
    }
    {
        Base b;
        b.d.bridges[0].kind = BridgeKind(2);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "bridge 'Ros2'", "unknown kind"));
    }
    // Limits.
    {
        Base b;
        b.d.safeties[0].upperLimits.pop_back();
        CHECK(EXPECT_ERROR(b.d, "bad-value", "2 lower limits and 1 upper"));
    }
    {
        Base b;
        b.d.safeties[0].lowerLimits[1] = 3; // above its upper limit
        CHECK(EXPECT_ERROR(b.d, "bad-value", "limits of joint 1", "ordered"));
    }
    {
        Base b;
        b.d.safeties[0].lowerLimits = {-1, -1, -1};
        b.d.safeties[0].upperLimits = {1, 1, 1};
        CHECK(EXPECT_ERROR(b.d, "bad-value", "bridge 'Ros2' has 2 joints",
                           "limits for 3"));
    }
    {
        Base b; // no limits at all is allowed
        b.d.safeties[0].lowerLimits.clear();
        b.d.safeties[0].upperLimits.clear();
        CHECK(EXPECT_OK(b.d, nullptr));
    }
    // Joints.
    {
        Base b;
        b.d.bridges[0].joints.clear();
        b.d.safeties[0].lowerLimits.clear();
        b.d.safeties[0].upperLimits.clear();
        CHECK(EXPECT_ERROR(b.d, "bad-value", "lists 0 joints"));
    }
    {
        Base b;
        b.d.bridges[0].joints[0].index = 8; // rigJointCount is 8
        CHECK(EXPECT_ERROR(b.d, "bad-index", "joint 0 of bridge 'Ros2'",
                           "index 8", "8 rig joints"));
    }
    {
        Base b;
        b.d.bridges[0].joints[1].index = 32;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "joint 1 of bridge 'Ros2'",
                           "32 host inputs"));
    }
    {
        Base b;
        b.d.bridges[0].joints[1].source = JointSource::OpOutput;
        b.d.bridges[0].joints[1].index = 4;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "4 published op outputs"));
    }
    {
        Base b;
        b.d.bridges[0].joints[0].index = kNone;
        CHECK(EXPECT_ERROR(b.d, "bad-index", "index none"));
    }
    {
        Base b;
        b.d.bridges[0].joints[0].parent = 3; // itself
        CHECK(EXPECT_ERROR(b.d, "bad-index", "parent joint 3"));
    }
    {
        Base b;
        b.d.bridges[0].joints[1].parent = 1; // not a pose-matrix joint
        CHECK(EXPECT_ERROR(b.d, "bad-index", "joint 1", "parent joint 1"));
    }
    {
        Base b;
        b.d.bridges[0].joints[0].axis[0] = 0;
        CHECK(EXPECT_ERROR(b.d, "bad-value", "no hinge axis"));
    }
    {
        Base b;
        b.d.bridges[0].joints[1].hardwareJoint.clear();
        CHECK(EXPECT_ERROR(b.d, "bad-value", "joint 1", "no hardware joint name"));
    }
    {
        Base b;
        b.d.bridges[0].joints[1].hardwareJoint = "left_hip_pitch_joint";
        CHECK(EXPECT_ERROR(b.d, "bad-value", "repeats hardware joint",
                           "left_hip_pitch_joint"));
    }
    {
        Base b;
        b.d.bridges[0].joints[0].source = JointSource(3);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "unknown source"));
    }
    // Warnings.
    {
        Base b;
        SafetyDesc spare;
        spare.label = "Spare";
        b.d.safeties.push_back(spare);
        b.d.innerRate = 1000;
        std::vector<Diagnostic> diags;
        CHECK(EXPECT_OK(b.d, nullptr, &diags));
        CHECK(Has(diags, kWarning, "unused-safety", {"safety 'Spare'"}));
        CHECK(Has(diags, kWarning, "inner-rate", {"bridge 'Ros2'"}));
        CHECK(Count(diags, kWarning) == 2 && Count(diags, kError) == 0);
    }
    // The limits of the new tables.
    {
        Base b;
        b.d.safeties.resize(kMaxSafeties + 1);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "safety table"));
    }
    {
        Base b;
        b.d.bridges.resize(kMaxBridges + 1, b.d.bridges[0]);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "bridge table"));
    }
    {
        Base b;
        b.d.inertializers.resize(kMaxInertializers + 1);
        CHECK(EXPECT_ERROR(b.d, "bad-value", "inertializer table"));
    }
}

} // namespace

int
main()
{
    TestClean();
    TestClipErrors();
    TestInertializeErrors();
    TestManipErrors();
    TestRobotErrors();
    return Finish("brainCompileFormat2");
}
