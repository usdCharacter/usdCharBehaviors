// Writes the fixtures the rig bridge's tests (brainE2ERigCApi,
// brainE2ERigCApiCompare) and the engine plugins' native tests run
// against, into the directory given:
//
//   ball.rigexec         usdRig's tutorial rolling ball, with two op
//                        outputs published (roll, movePosed) as
//                        tests/brainE2ERig.cpp publishes them
//   ball_one.rigexec     the same rig publishing only roll: another table
//   ball.brainexec       a brain authored against ball.rigexec: the Move
//                        channel drives Move.avars:tx / ty, taps read the
//                        ball back, an Idle/Rolling machine follows the
//                        taps, a StartedRolling event, a capsule
//                        locomotion, a raycast sensor, an Out channel, and
//                        a hardware bridge of three joints (the Roll
//                        joint's hinge angle, the roll op output, the
//                        value written to Move.avars:tx) behind a Safety
//   example.brainexec    the repository's example brain (pinned to a rig
//                        that does not exist), for the refusal tests
//
// usage: brainE2ERigFixtures <usdBrain source dir> <out dir>
#include "exampleBrain.h"
#include "rigSupport.h"

#include "brainBinary/binary.h"
#include "brainRig/rigBinding.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace e2e;

namespace {

const char kTx[] = "/BallAsset/Rig/Controls/Move.avars:tx";
const char kTy[] = "/BallAsset/Rig/Controls/Move.avars:ty";

bool
WriteFile(const std::string &path, const std::vector<uint8_t> &bytes)
{
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (!file) {
        std::printf("cannot write %s\n", path.c_str());
        return false;
    }
    const size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    const bool closed = std::fclose(file) == 0;
    if (written != bytes.size() || !closed) {
        std::printf("short write to %s\n", path.c_str());
        return false;
    }
    return true;
}

bool
WriteProgramFile(const BrainDesc &desc, const std::string &path)
{
    const std::shared_ptr<const Program> program = CompileDesc(desc);
    if (!program)
        return false;
    std::string error;
    std::vector<uint8_t> bytes;
    if (!WriteProgram(*program, &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return false;
    }
    return WriteFile(path, bytes);
}

bool
AuthorBallBrain(const rigExec::RigExecRuntimeReader &reader, BrainDesc *out)
{
    size_t tx = 0, ty = 0, rollOutput = 0, posedOutput = 0;
    if (!reader.FindHostInput(kTx, &tx) || !reader.FindHostInput(kTy, &ty) ||
        !reader.FindOpOutput("roll", &rollOutput) ||
        !reader.FindOpOutput("movePosed", &posedOutput)) {
        std::printf("the rig lacks the inputs or outputs the brain needs\n");
        return false;
    }
    const uint8_t txKind = uint8_t(reader.GetHostInputInfo(tx).kind);
    const uint8_t tyKind = uint8_t(reader.GetHostInputInfo(ty).kind);

    DescBuilder b;
    b.d.label = "BallDriver";
    b.d.tickRate = 60;
    b.d.seed = 7;
    b.d.rig = MakeRigPin(MakeRigTable(reader));
    b.d.rigInputCount = uint32_t(reader.GetHostInputCount());
    b.d.rigOpOutputCount = uint32_t(reader.GetOpOutputCount());
    b.d.manipReleaseBlend = 0.1;

    b.Source("Player", SourceKind::Player, 10);
    b.Source("Ai", SourceKind::Ai, 0);
    const uint32_t move = b.Slot("move", ValueType::Float2);
    const uint32_t held = b.Slot("manip:held", ValueType::Bool);
    b.d.manipHeldSlot = held;
    const uint32_t chMove = b.Channel("Move", ValueType::Float2, move);
    b.d.channels[chMove].semantic = ChannelSemantic::Move;

    const uint32_t split = b.Node("Split", "vec.break2", {DescRef::Slot(move)});
    const uint32_t bindTx = b.RigBinding("MoveTx", DescRef::Node(split, 0), uint32_t(tx), txKind);
    const uint32_t bindTy = b.RigBinding("MoveTy", DescRef::Node(split, 1), uint32_t(ty), tyKind);
    b.d.outputs[bindTx].targetKind = TargetKind::HostInput;
    b.d.outputs[bindTy].targetKind = TargetKind::HostInput;

    const uint32_t ballPos = b.Slot("ball:pos", ValueType::Float3);
    const uint32_t roll = b.Slot("ball:roll", ValueType::Float);
    b.Tap("BallPos", uint32_t(posedOutput), ValueType::Float3, ballPos);
    b.Tap("BallRoll", uint32_t(rollOutput), ValueType::Float, roll);
    b.Channel("RollOut", ValueType::Float, roll, ChannelDirection::Out);

    const uint32_t distance = b.Node("Distance", "vec.length3", {DescRef::Slot(ballPos)});
    const uint32_t away = b.Node("Away", "compare.greater",
                                 {DescRef::Node(distance), DescRef::Const(Value::Float(0.5f))});
    const uint32_t home = b.Node("Home", "bool.not", {DescRef::Node(away)});
    const uint32_t machine = b.Machine("Main");
    const uint32_t idle = b.State("Idle", machine);
    const uint32_t rolling = b.State("Rolling", machine);
    b.Transition("Start", idle, rolling, DescRef::Node(away));
    b.Transition("Stop", rolling, idle, DescRef::Node(home));
    b.Event("StartedRolling", DescRef::Node(away), {ballPos, roll});

    const uint32_t locomotion = b.Locomotion("Capsule", DescRef::Slot(move));
    b.d.outputs[locomotion].mode = LocomotionMode::Capsule;

    const uint32_t ahead = b.Slot("ahead", ValueType::Float);
    const uint32_t sensor = b.Sensor("Ahead", ahead, 30);
    b.d.sensors[sensor].kind = SensorKind::Raycast;
    b.d.sensors[sensor].range = 12;
    b.d.sensors[sensor].fov = 0;
    b.d.sensors[sensor].filterTags = {"Wall"};
    b.Channel("AheadOut", ValueType::Float, ahead, ChannelDirection::Out);

    // The robot path: one bridge, one joint per source kind.
    const char kRollPath[] = "/BallAsset/Rig/Joints/Root/Squash/Roll";
    const auto poses = reader.GetJointPoseMatrices();
    uint32_t rollJoint = kNone, squashJoint = kNone;
    for (size_t j = 0; j < poses.size(); ++j) {
        if (poses[j].path == kRollPath)
            rollJoint = uint32_t(j);
        if (poses[j].path == "/BallAsset/Rig/Joints/Root/Squash")
            squashJoint = uint32_t(j);
    }
    if (rollJoint == kNone || squashJoint == kNone) {
        std::printf("the rig lacks the Roll and Squash joints\n");
        return false;
    }
    b.d.rigJointCount = uint32_t(poses.size());
    SafetyDesc safety;
    safety.label = "BallSafety";
    safety.guards = {bindTx};
    safety.maxVelocity = 4;
    b.d.safeties.push_back(safety);
    BridgeDesc bridge;
    bridge.label = "BallBridge";
    bridge.kind = BridgeKind::Custom;
    bridge.safety = 0;
    bridge.rate = 500;
    BridgeJointDef joint;
    joint.source = JointSource::PoseMatrix;
    joint.index = rollJoint;
    joint.parent = squashJoint;
    joint.axis[0] = 0;
    joint.axis[2] = 1;
    joint.rigJoint = kRollPath;
    joint.hardwareJoint = "roll_joint";
    bridge.joints.push_back(joint);
    joint = BridgeJointDef();
    joint.source = JointSource::OpOutput;
    joint.index = uint32_t(rollOutput);
    joint.hardwareJoint = "roll_output";
    bridge.joints.push_back(joint);
    joint = BridgeJointDef();
    joint.source = JointSource::RigInput;
    joint.index = uint32_t(tx);
    joint.hardwareJoint = "tx_written";
    bridge.joints.push_back(joint);
    b.d.bridges.push_back(bridge);

    *out = b.d;
    return true;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 3) {
        std::printf("usage: brainE2ERigFixtures <usdBrain source dir> <out dir>\n");
        return 2;
    }
    const std::string source = argv[1];
    const std::string outDir = argv[2];

    std::vector<uint8_t> rig;
    if (!LoadFile(source + "/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec", &rig))
        return 1;
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("registry: %s\n", error.c_str());
        return 1;
    }

    const Publish both[] = {
        {"DoubleMath", 0, "out", "roll"},
        {"ComposeSlot", 0, "posedMatrix", "movePosed"},
    };
    std::vector<uint8_t> published = rig, publishedOne = rig;
    if (!PublishOpOutputs(&published, both, 2, &error) ||
        !PublishOpOutputs(&publishedOne, both, 1, &error)) {
        std::printf("publish: %s\n", error.c_str());
        return 1;
    }
    auto reader = rigExec::RigExecRuntimeReader::Open(
        published.data(), published.size(), rigExec::RigExecBuiltinRegistrations(), &error);
    if (!reader) {
        std::printf("open: %s\n", error.c_str());
        return 1;
    }
    // A fresh reader lists its joints after its first evaluation.
    if (!reader->Execute(&error)) {
        std::printf("execute: %s\n", error.c_str());
        return 1;
    }
    BrainDesc ball;
    if (!AuthorBallBrain(*reader, &ball))
        return 1;

    if (!WriteFile(outDir + "/ball.rigexec", published) ||
        !WriteFile(outDir + "/ball_one.rigexec", publishedOne) ||
        !WriteProgramFile(ball, outDir + "/ball.brainexec") ||
        !WriteProgramFile(BuildExampleBrain().desc, outDir + "/example.brainexec"))
        return 1;
    std::printf("wrote the fixtures to %s\n", outDir.c_str());
    return 0;
}
