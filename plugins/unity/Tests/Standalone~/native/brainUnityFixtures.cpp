// Writes the fixtures of the Unity plugin's standalone tests and the C++
// reference record of the shared script (script.h):
//
//     brainUnityFixtures <tutorial_rolling_ball.rigexec> <out-dir>
//
//     <out-dir>/ball.rigexec       the fixture, publishing two op outputs
//     <out-dir>/ball.brainexec     a brain authored against it
//     <out-dir>/reference_cpp.txt  the script run through brainRuntime and
//                                  brainRig in C++ (record.h)
//
// The brain is brainE2ERig's ball driver plus what the plugin's bridges
// need to see: a second source, an Out channel, a capsule Locomotion, an
// event with a window, a fire event and a raycast sensor with filter tags.
// Test-only; it includes the repository's test headers.
#include "exampleBrain.h"
#include "rigSupport.h"

#include "record.h"
#include "script.h"

#include "brainBinary/binary.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace brain;
using e2e::DescBuilder;

namespace {

const char kTx[] = "/BallAsset/Rig/Controls/Move.avars:tx";
const char kTy[] = "/BallAsset/Rig/Controls/Move.avars:ty";

const e2e::Publish kPublished[] = {
    {"DoubleMath", 0, "out", "roll"},
    {"ComposeSlot", 0, "posedMatrix", "movePosed"},
};

bool
WriteFile(const std::string &path, const std::vector<uint8_t> &bytes)
{
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (!file) {
        std::printf("cannot write %s\n", path.c_str());
        return false;
    }
    const size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    return std::fclose(file) == 0 && written == bytes.size();
}

std::unique_ptr<rigExec::RigExecRuntimeReader>
OpenReader(const std::vector<uint8_t> &bytes)
{
    std::string error;
    auto reader = rigExec::RigExecRuntimeReader::Open(
        bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(),
        &error);
    if (!reader)
        std::printf("open: %s\n", error.c_str());
    return reader;
}

bool
AuthorBrain(const rigExec::RigExecRuntimeReader &reader, BrainDesc *out)
{
    size_t tx = 0, ty = 0, rollOutput = 0, posedOutput = 0;
    if (!reader.FindHostInput(kTx, &tx) || !reader.FindHostInput(kTy, &ty) ||
        !reader.FindOpOutput("roll", &rollOutput) ||
        !reader.FindOpOutput("movePosed", &posedOutput)) {
        std::printf("the rig lacks Move.avars:tx / ty or roll / movePosed\n");
        return false;
    }
    const uint8_t txKind = uint8_t(reader.GetHostInputInfo(tx).kind);
    const uint8_t tyKind = uint8_t(reader.GetHostInputInfo(ty).kind);

    DescBuilder b;
    b.d.label = "UnityBall";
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
    const uint32_t ballPos = b.Slot("ball:pos", ValueType::Float3);
    const uint32_t roll = b.Slot("ball:roll", ValueType::Float);
    const uint32_t ground = b.Slot("ground:dist", ValueType::Float);

    const uint32_t chMove = b.Channel("Move", ValueType::Float2, move);
    b.d.channels[chMove].semantic = ChannelSemantic::Move;
    b.Channel("Roll", ValueType::Float, roll, ChannelDirection::Out);

    const uint32_t split = b.Node("Split", "vec.break2", {DescRef::Slot(move)});
    const uint32_t bindTx = b.RigBinding("MoveTx", DescRef::Node(split, 0),
                                         uint32_t(tx), txKind);
    const uint32_t bindTy = b.RigBinding("MoveTy", DescRef::Node(split, 1),
                                         uint32_t(ty), tyKind);
    b.d.outputs[bindTx].targetKind = TargetKind::HostInput;
    b.d.outputs[bindTy].targetKind = TargetKind::HostInput;

    b.Tap("BallPos", uint32_t(posedOutput), ValueType::Float3, ballPos);
    b.Tap("BallRoll", uint32_t(rollOutput), ValueType::Float, roll);
    const uint32_t distance =
        b.Node("Distance", "vec.length3", {DescRef::Slot(ballPos)});
    const uint32_t away =
        b.Node("Away", "compare.greater",
               {DescRef::Node(distance), DescRef::Const(Value::Float(0.5f))});
    const uint32_t home = b.Node("Home", "bool.not", {DescRef::Node(away)});
    const uint32_t machine = b.Machine("Main");
    const uint32_t idle = b.State("Idle", machine);
    const uint32_t rolling = b.State("Rolling", machine);
    b.Transition("Start", idle, rolling, DescRef::Node(away));
    b.Transition("Stop", rolling, idle, DescRef::Node(home));

    const uint32_t started =
        b.Event("StartedRolling", DescRef::Node(away), {ballPos, roll});
    b.d.outputs[started].window = 0.05; // 3 ticks at 60 Hz
    b.Event("Stopped", DescRef::Node(home), {ground});

    const uint32_t locomotion = b.Locomotion("Walk", DescRef::Slot(move));
    b.d.outputs[locomotion].mode = LocomotionMode::Capsule;

    const uint32_t sensor = b.Sensor("GroundProbe", ground, 30);
    b.d.sensors[sensor].kind = SensorKind::Raycast;
    b.d.sensors[sensor].range = 20;
    b.d.sensors[sensor].fov = 30;
    b.d.sensors[sensor].originInput = uint32_t(tx);
    b.d.sensors[sensor].filterTags = {"Ground", "Walkable"};

    *out = b.d;
    return true;
}

// The host the reference run logs through; rig calls go to brainRig.
class LogHost : public Host {
public:
    record_log log{};
    uint32_t queries = 0;

    bool SetRigInput(uint32_t, uint8_t, const void *) override { return false; }
    bool ResetRigInput(uint32_t) override { return false; }
    void CommitRigInputs() override {}

    bool
    QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        float value = 0;
        const int answered = script_sensor_answer(++queries, &value);
        record_sensor(&log, sensor, answered);
        if (!answered)
            return false;
        *result = Value::Float(value);
        *confidence = SCRIPT_SENSOR_CONFIDENCE;
        return true;
    }

    void
    EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
              size_t count) override
    {
        std::vector<uint8_t> types(count);
        std::vector<int32_t> is(count);
        std::vector<float> fs(count * 4);
        for (size_t k = 0; k < count; ++k) {
            types[k] = uint8_t(payload[k].type);
            is[k] = payload[k].i;
            std::memcpy(&fs[k * 4], payload[k].f, sizeof(payload[k].f));
        }
        record_event(&log, output, unsigned(phase), count, types.data(),
                     is.data(), fs.data());
    }

    void
    MoveCapsule(const float velocity[3], float dt) override
    {
        record_move(&log, velocity, dt);
    }
};

bool
RunReference(const std::vector<uint8_t> &rigBytes,
             const std::vector<uint8_t> &brainBytes, const std::string &path)
{
    auto reader = OpenReader(rigBytes);
    if (!reader)
        return false;
    auto program = std::make_shared<Program>();
    std::string error;
    if (!ReadProgram(brainBytes.data(), brainBytes.size(), program.get(), &error)) {
        std::printf("ReadProgram: %s\n", error.c_str());
        return false;
    }
    if (!CheckRigPin(*program, *reader, &error)) {
        std::printf("CheckRigPin: %s\n", error.c_str());
        return false;
    }
    LogHost other;
    RigHost host(reader.get(), &other);
    auto brain = Brain::Create(program, &host, program->seed, &error);
    auto taps = TapReader::Create(*program, *reader, &error);
    if (!brain || !taps) {
        std::printf("create: %s\n", error.c_str());
        return false;
    }
    const uint32_t chMove = 0, player = 0, ai = 1;
    size_t tx = 0;
    reader->FindHostInput(kTx, &tx);

    const auto evaluate = [&]() {
        if (!reader->Execute(&error)) {
            std::printf("Execute: %s\n", error.c_str());
            return false;
        }
        taps->Visit([&](uint32_t tap, const Value &value) {
            brain->FeedTap(tap, value);
        });
        return true;
    };
    if (!evaluate())
        return false;

    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (!file)
        return false;
    std::vector<uint8_t> snapshot;
    for (uint64_t tick = 1; tick <= SCRIPT_LAST_TICK; ++tick) {
        float m[2];
        if (tick == SCRIPT_AI_OFF_TICK)
            brain->SetSourceEnabled(ai, false);
        if (tick == SCRIPT_AI_ON_TICK)
            brain->SetSourceEnabled(ai, true);
        if (script_player_move(tick, m))
            brain->PushInput(chMove, player, Value::Float2(m[0], m[1]));
        if (script_ai_move(tick, m))
            brain->PushInput(chMove, ai, Value::Float2(m[0], m[1]));
        if (tick >= SCRIPT_DRAG_FIRST && tick <= SCRIPT_DRAG_LAST)
            brain->PushDrag(uint32_t(tx), Value::Float(SCRIPT_DRAG_VALUE), true);
        if (tick == SCRIPT_DRAG_LAST + 1)
            brain->PushDrag(uint32_t(tx), Value(), false);

        other.log.size = 0;
        other.log.text[0] = '\0';
        brain->Tick();
        if (host.GetFailureCount()) {
            std::printf("rig write refused: %s\n", host.GetLastError().c_str());
            std::fclose(file);
            return false;
        }
        if (!evaluate()) {
            std::fclose(file);
            return false;
        }
        snapshot.resize(brain->Snapshot(nullptr, 0));
        brain->Snapshot(snapshot.data(), snapshot.size());
        std::vector<uint8_t> joints;
        for (const auto &joint : reader->GetJointPoseMatrices()) {
            const uint8_t *bytes =
                reinterpret_cast<const uint8_t *>(&joint.matrix._mtx);
            joints.insert(joints.end(), bytes, bytes + sizeof(joint.matrix._mtx));
        }
        std::fprintf(file, "tick %llu\n", (unsigned long long)tick);
        record_hex(file, "snap", snapshot.data(), snapshot.size());
        record_hex(file, "joints", joints.data(), joints.size());
        std::fputs(other.log.text, file);
        std::fputs("end\n", file);
    }
    return std::fclose(file) == 0;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 3) {
        std::printf("usage: brainUnityFixtures <tutorial_rolling_ball.rigexec> "
                    "<out-dir>\n");
        return 2;
    }
    std::vector<uint8_t> rigBytes;
    if (!e2e::LoadFile(argv[1], &rigBytes))
        return 1;
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("op registry: %s\n", error.c_str());
        return 1;
    }
    if (!e2e::PublishOpOutputs(&rigBytes, kPublished,
                               sizeof(kPublished) / sizeof(kPublished[0]),
                               &error)) {
        std::printf("publish: %s\n", error.c_str());
        return 1;
    }
    auto reader = OpenReader(rigBytes);
    if (!reader)
        return 1;
    BrainDesc desc;
    if (!AuthorBrain(*reader, &desc))
        return 1;
    const std::shared_ptr<const Program> program = e2e::CompileDesc(desc);
    if (!program)
        return 1;
    std::vector<uint8_t> brainBytes;
    if (!WriteProgram(*program, &brainBytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return 1;
    }
    const std::string dir = argv[2];
    if (!WriteFile(dir + "/ball.rigexec", rigBytes) ||
        !WriteFile(dir + "/ball.brainexec", brainBytes))
        return 1;
    if (!RunReference(rigBytes, brainBytes, dir + "/reference_cpp.txt"))
        return 1;
    std::printf("wrote ball.rigexec (%zu bytes), ball.brainexec (%zu bytes) and "
                "reference_cpp.txt to %s\n",
                rigBytes.size(), brainBytes.size(), dir.c_str());
    return 0;
}
