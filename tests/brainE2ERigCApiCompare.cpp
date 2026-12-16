// The rig bridge (brain_rig_c) against the C++ libraries, on the real
// rolling-ball rig with published op outputs (brainE2ERigFixtures):
//
//   brain_rig_open / brain_rig_driver_create   (the importer's checks)
//   brain_push_input_from                      (the channel adapter)
//   brain_rig_driver_step                      (tick, rig Execute, taps)
//   brain_rig_joint_pose_matrices_d / _rest_   (the pose bridge)
//   brain_rig_joint_angles_read                (the robot path)
//   move_capsule / emit_event / query_sensor   (the other bridges)
//
// Every tick is compared bit for bit with the same loop run through the
// C++ libraries directly (brain::Brain, brain::RigHost, TapReader,
// JointAngleReader), the path tests/brainE2ERig.cpp verifies. Then a
// rollback with the pending resets applied before the replay, and a
// rollback whose sensor answers come from the recording. Ported from the
// Unreal plugin's shim test, which the unified bridge replaced.
//
// usage: brainE2ERigCApiCompare <fixture dir>
#include "brain_rig_c.h"

#include "brainBinary/binary.h"
#include "brainRig/jointAngles.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                       \
        }                                                                      \
    } while (0)

std::vector<uint8_t>
Load(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        std::printf("cannot open %s\n", path.c_str());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file),
                                std::istreambuf_iterator<char>());
}

const uint64_t kLastTick = 30;
const uint64_t kDragFirst = 16, kDragLast = 19;
const float kSensorAnswer = 2.5f;

/// The Move the player pushes before tick `tick`; false for none.
bool
MoveAt(uint64_t tick, float out[2])
{
    if (tick >= 3 && tick <= 9) {
        out[0] = 1.5f + 0.25f * float(tick);
        out[1] = 0.125f * float(tick);
    } else if (tick == 10 || tick == 11) {
        out[0] = out[1] = 0;
    } else if (tick >= 12) {
        out[0] = 1;
        out[1] = 0.25f;
    } else {
        return false;
    }
    return true;
}

/// What the engine's callbacks saw.
struct Engine {
    int capsuleCalls = 0;
    float lastVelocity[3] = {0, 0, 0};
    float lastDt = 0;
    int events = 0;
    uint32_t lastEvent = BRAIN_NONE;
    uint8_t lastPhase = 0xff;
    size_t lastPayloadCount = 0;
    int queries = 0;
    bool suppressEvents = false;
};

int BRAIN_C_CALL
QuerySensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    Engine *engine = static_cast<Engine *>(ctx);
    ++engine->queries;
    (void)sensor;
    result->f[0] = kSensorAnswer;
    *confidence = 0.75f;
    return 1;
}

void BRAIN_C_CALL
EmitEvent(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload, size_t count)
{
    Engine *engine = static_cast<Engine *>(ctx);
    (void)payload;
    ++engine->events;
    engine->lastEvent = event;
    engine->lastPhase = phase;
    engine->lastPayloadCount = count;
}

void BRAIN_C_CALL
MoveCapsule(void *ctx, const float velocity[3], float dt)
{
    Engine *engine = static_cast<Engine *>(ctx);
    ++engine->capsuleCalls;
    std::memcpy(engine->lastVelocity, velocity, sizeof(engine->lastVelocity));
    engine->lastDt = dt;
}

brain_host
MakeHost(Engine *engine)
{
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = engine;
    host.query_sensor = &QuerySensor;
    host.emit_event = &EmitEvent;
    host.move_capsule = &MoveCapsule;
    return host;
}

/// The C++ reference's other host: the same answers as Engine.
class ReferenceOther : public brain::Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return false; }
    bool ResetRigInput(uint32_t) override { return false; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, brain::Value *result, float *confidence) override
    {
        result->f[0] = kSensorAnswer;
        *confidence = 0.75f;
        return true;
    }
    void EmitEvent(uint32_t, brain::EventPhase, const brain::Value *, size_t) override {}
    void MoveCapsule(const float *, float) override {}
};

struct TickRecord {
    std::vector<uint8_t> snapshot;
    std::vector<double> joints, rest;
    std::vector<double> angles; // empty when the read had no target
};

/// The loop through the C++ libraries.
std::vector<TickRecord>
RunReference(const std::vector<uint8_t> &rigBytes, const std::vector<uint8_t> &brainBytes)
{
    std::vector<TickRecord> records(kLastTick + 1);
    std::string error;
    auto reader = rigExec::RigExecRuntimeReader::Open(
        rigBytes.data(), rigBytes.size(), rigExec::RigExecBuiltinRegistrations(), &error);
    auto program = std::make_shared<brain::Program>();
    CHECK(reader && brain::ReadProgram(brainBytes.data(), brainBytes.size(), program.get(), &error));
    if (!reader)
        return records;
    ReferenceOther other;
    brain::RigHost host(reader.get(), &other);
    auto brain = brain::Brain::Create(program, &host, program->seed, &error);
    auto taps = brain::TapReader::Create(*program, *reader, &error);
    auto angles = brain::JointAngleReader::Create(*program, 0, *reader, &error);
    CHECK(brain && taps && angles);
    if (!brain || !taps || !angles)
        return records;
    size_t tx = 0;
    CHECK(reader->FindHostInput("/BallAsset/Rig/Controls/Move.avars:tx", &tx));
    const uint32_t channel = 0, player = 0;
    const auto evaluate = [&]() {
        CHECK(reader->Execute(&error));
        taps->Visit([&](uint32_t tap, const brain::Value &value) { brain->FeedTap(tap, value); });
    };
    evaluate();
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        float move[2];
        if (MoveAt(tick, move))
            CHECK(brain->PushInput(channel, player, brain::Value::Float2(move[0], move[1])));
        if (tick >= kDragFirst && tick <= kDragLast)
            CHECK(brain->PushDrag(uint32_t(tx), brain::Value::Float(7), true));
        if (tick == kDragLast + 1)
            CHECK(brain->PushDrag(uint32_t(tx), brain::Value(), false));
        brain->Tick();
        evaluate();
        TickRecord &record = records[tick];
        record.snapshot.resize(brain->Snapshot(nullptr, 0));
        brain->Snapshot(record.snapshot.data(), record.snapshot.size());
        for (const auto &joint : reader->GetJointPoseMatrices())
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    record.joints.push_back(double(joint.matrix._mtx[r][c]));
        for (const auto &joint : reader->GetJointRestMatrices())
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    record.rest.push_back(double(joint.matrix._mtx[r][c]));
        const auto rigInput = [](void *ctx, uint32_t input, double *value) {
            brain::Value v;
            if (!static_cast<const brain::Brain *>(ctx)->GetLastRigWrite(input, &v) ||
                v.type != brain::ValueType::Float)
                return false;
            *value = double(v.f[0]);
            return true;
        };
        std::vector<double> got(angles->GetJointCount());
        if (angles->Read(*reader, rigInput, brain.get(), got.data(), got.size()))
            record.angles = got;
    }
    return records;
}

std::vector<double>
Joints(const brain_rig *rig)
{
    std::vector<double> joints(size_t(brain_rig_joint_count(rig)) * 16);
    brain_rig_joint_pose_matrices_d(rig, joints.data(), brain_rig_joint_count(rig));
    return joints;
}

std::vector<double>
Rest(brain_rig *rig)
{
    std::vector<double> joints(size_t(brain_rig_joint_count(rig)) * 16);
    brain_rig_joint_rest_matrices_d(rig, joints.data(), brain_rig_joint_count(rig));
    return joints;
}

bool
SameBits(const std::vector<double> &a, const std::vector<double> &b)
{
    return a.size() == b.size() &&
           std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

std::vector<uint8_t>
Snapshot(const brain_instance *brain)
{
    std::vector<uint8_t> bytes(brain_snapshot(brain, nullptr, 0));
    CHECK(brain_snapshot(brain, bytes.data(), bytes.size()) == bytes.size());
    return bytes;
}

brain_value
Float2(float x, float y)
{
    brain_value value;
    std::memset(&value, 0, sizeof(value));
    value.type = BRAIN_FLOAT2;
    value.f[0] = x;
    value.f[1] = y;
    return value;
}

brain_value
Float(float x)
{
    brain_value value;
    std::memset(&value, 0, sizeof(value));
    value.type = BRAIN_FLOAT;
    value.f[0] = x;
    return value;
}

void
TestLoop(const std::vector<uint8_t> &rigBytes, const std::vector<uint8_t> &brainBytes)
{
    const std::vector<TickRecord> reference = RunReference(rigBytes, brainBytes);

    char *error = nullptr;
    brain_rig *rig = brain_rig_open(rigBytes.data(), rigBytes.size(), &error);
    Engine engine;
    const brain_host host = MakeHost(&engine);
    brain_program *loaded = brain_load(brainBytes.data(), brainBytes.size(), nullptr);
    brain_rig_driver *driver =
        rig && loaded ? brain_rig_driver_create(rig, loaded, &host,
                                                brain_program_seed(loaded), &error)
                      : nullptr;
    if (error)
        std::printf("driver: %s\n", error);
    CHECK(driver && !error);
    if (!driver) {
        brain_free_string(error);
        brain_program_free(loaded);
        brain_rig_close(rig);
        return;
    }
    brain_instance *brain = brain_rig_driver_brain(driver);
    const brain_program *program = loaded;
    brain_rig_joint_angles *angles = brain_rig_joint_angles_create(rig, program, 0, &error);
    CHECK(angles && !error);
    const uint32_t move = brain_program_find_channel(program, "Move");
    const uint32_t player = brain_program_find_source(program, "Player");
    const uint32_t machine = 0;
    const uint32_t idle = 0, rolling = 1;
    const uint32_t aheadSlot = brain_program_find_slot(program, "ahead");
    const uint32_t aheadOut = brain_program_find_channel(program, "AheadOut");
    const uint32_t rollOut = brain_program_find_channel(program, "RollOut");
    const uint32_t tx = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:tx");
    CHECK(move != BRAIN_NONE && player != BRAIN_NONE && aheadSlot != BRAIN_NONE);
    CHECK(std::strcmp(brain_program_state_label(program, rolling), "Rolling") == 0);
    CHECK(brain_program_sensor_count(program) == 1);
    CHECK(brain_program_sensor_kind(program, 0) == 3);
    CHECK(std::strcmp(brain_program_sensor_filter_tag(program, 0, 0), "Wall") == 0);
    const uint32_t period = brain_program_sensor_period_ticks(program, 0);
    CHECK(period == 2);

    CHECK(brain_rig_driver_evaluate(driver, &error) == 1);
    CHECK(brain_rig_driver_taps_fed(driver) == 2);

    brain_value lastWrite;
    CHECK(brain_get_last_rig_write(brain, tx, &lastWrite) == 0);

    int startedEvents = 0;
    uint32_t previousState = idle;
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        float m[2];
        if (MoveAt(tick, m)) {
            const brain_value v = Float2(m[0], m[1]);
            CHECK(brain_push_input_from(brain, move, player, &v) == 1);
        }
        if (tick >= kDragFirst && tick <= kDragLast) {
            const brain_value v = Float(7);
            CHECK(brain_push_drag(brain, tx, &v, 1) == 1);
        }
        if (tick == kDragLast + 1)
            CHECK(brain_push_drag(brain, tx, nullptr, 0) == 1);
        const int eventsBefore = engine.events;
        const int capsuleBefore = engine.capsuleCalls;
        const int queriesBefore = engine.queries;
        CHECK(brain_rig_driver_step(driver, &error) == 1);
        CHECK(brain_rig_failure_count(rig) == 0);
        CHECK(brain_tick_count(brain) == tick);

        // Bit for bit the C++ loop.
        const std::vector<uint8_t> snapshot = Snapshot(brain);
        const std::vector<double> joints = Joints(rig);
        CHECK(snapshot == reference[tick].snapshot);
        CHECK(SameBits(joints, reference[tick].joints));
        CHECK(SameBits(Rest(rig), reference[tick].rest));
        std::vector<double> got(3, 9.0);
        const bool read =
            brain_rig_joint_angles_read(angles, rig, brain, got.data(), 3) == 1;
        CHECK(read == !reference[tick].angles.empty());
        if (read)
            CHECK(SameBits(got, reference[tick].angles));

        // The capsule is always active: one call per tick, dt one step.
        CHECK(engine.capsuleCalls == capsuleBefore + 1);
        CHECK(std::fabs(engine.lastDt - 1.0f / 60.0f) < 1e-6f);
        for (float component : engine.lastVelocity)
            CHECK(std::isfinite(component));

        // The sensor is asked every `period` ticks; the answer is in the
        // slot from the next tick on.
        if (engine.queries != queriesBefore) {
            brain_value ahead;
            CHECK(brain_get_slot(brain, aheadSlot, &ahead) == 1);
        }
        if (tick >= 2 * period + 1) {
            brain_value ahead;
            CHECK(brain_get_out_channel(brain, aheadOut, &ahead) == 1);
            CHECK(ahead.type == BRAIN_FLOAT && ahead.f[0] == kSensorAnswer);
        }
        brain_value roll;
        CHECK(brain_get_out_channel(brain, rollOut, &roll) == 1 && roll.type == BRAIN_FLOAT);

        const uint32_t state = brain_get_active_state(brain, machine);
        if (state == rolling && previousState == idle) {
            CHECK(engine.events == eventsBefore + 1);
            CHECK(engine.lastPhase == BRAIN_PHASE_FIRE);
            CHECK(engine.lastPayloadCount == 2);
            CHECK(brain_program_output_kind(program, engine.lastEvent) == BRAIN_OUTPUT_EVENT);
            ++startedEvents;
        }
        previousState = state;

        // What the brain last wrote to tx.
        CHECK(brain_get_last_rig_write(brain, tx, &lastWrite) == 1 &&
              lastWrite.type == BRAIN_FLOAT);
        const double last[1] = {double(lastWrite.f[0])};
        if (tick >= kDragFirst && tick <= kDragLast)
            CHECK(last[0] == 7.0);
        else if (MoveAt(tick, m) && tick < kDragFirst)
            CHECK(last[0] == double(m[0]));

        // The Root joint follows tx (row 3, translation).
        for (uint32_t j = 0; j < brain_rig_joint_count(rig); ++j)
            if (std::strcmp(brain_rig_joint_path(rig, j), "/BallAsset/Rig/Joints/Root") == 0)
                CHECK(std::fabs(joints[size_t(j) * 16 + 12] - last[0]) < 1e-5);
    }
    CHECK(startedEvents >= 1);
    CHECK(engine.queries == int(kLastTick / period) || engine.queries == int(kLastTick / period) + 1);
    std::printf("loop: %d ticks matched the C++ run (snapshots, poses, rest, joint "
                "angles); %d capsule calls, %d events, %d sensor queries\n",
                int(kLastTick), engine.capsuleCalls, engine.events, engine.queries);

    brain_rig_joint_angles_destroy(angles);
    brain_rig_driver_destroy(driver);
    brain_program_free(loaded);
    brain_rig_close(rig);
}

/// Restore a snapshot after mispredicted ticks and replay: from the first
/// replayed tick on, the rig's joints are the straight run's.
void
TestRollback(const std::vector<uint8_t> &rigBytes, const std::vector<uint8_t> &brainBytes)
{
    const uint64_t kFrom = 8, kWrong = 5, kLast = 20;
    struct Run {
        brain_rig *rig = nullptr;
        brain_program *program = nullptr;
        brain_rig_driver *driver = nullptr;
        Engine engine;
        uint32_t move = 0, spare = BRAIN_NONE;

        bool Open(const std::vector<uint8_t> &rigData, const std::vector<uint8_t> &brainData)
        {
            rig = brain_rig_open(rigData.data(), rigData.size(), nullptr);
            program = brain_load(brainData.data(), brainData.size(), nullptr);
            const brain_host host = MakeHost(&engine);
            driver = rig && program
                         ? brain_rig_driver_create(rig, program, &host,
                                                   brain_program_seed(program), nullptr)
                         : nullptr;
            if (!driver)
                return false;
            move = brain_program_find_channel(program, "Move");
            // A double host input no output writes: a drag on it is the
            // only write, so a rollback past the drag must reset it.
            const uint32_t tx = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:tx");
            const uint32_t ty = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:ty");
            for (uint32_t i = 0; i < brain_rig_host_input_count(rig); ++i)
                if (i != tx && i != ty && brain_rig_host_input_kind(rig, i) == 0) {
                    spare = i;
                    break;
                }
            return brain_rig_driver_evaluate(driver, nullptr) == 1;
        }
        void Step(float x, float y, bool drag)
        {
            brain_instance *brain = brain_rig_driver_brain(driver);
            const brain_value v = Float2(x, y);
            CHECK(brain_push_input(brain, move, &v) == 1);
            if (drag && spare != BRAIN_NONE) {
                const brain_value d = Float(0.5f);
                CHECK(brain_push_drag(brain, spare, &d, 1) == 1);
            }
            CHECK(brain_rig_driver_step(driver, nullptr) == 1);
        }
        ~Run()
        {
            brain_rig_driver_destroy(driver);
            brain_program_free(program);
            brain_rig_close(rig);
        }
    };
    const auto truth = [](uint64_t tick, float *x, float *y) {
        *x = 0.25f * float(tick % 5);
        *y = 0.1f;
    };

    Run straight, rolled;
    CHECK(straight.Open(rigBytes, brainBytes) && rolled.Open(rigBytes, brainBytes));
    if (!straight.driver || !rolled.driver)
        return;
    CHECK(rolled.spare != BRAIN_NONE);
    std::vector<std::vector<double>> straightJoints(kLast + 1);
    for (uint64_t tick = 1; tick <= kLast; ++tick) {
        float x, y;
        truth(tick, &x, &y);
        straight.Step(x, y, false);
        straightJoints[tick] = Joints(straight.rig);
    }

    std::vector<uint8_t> saved;
    for (uint64_t tick = 1; tick <= kFrom; ++tick) {
        float x, y;
        truth(tick, &x, &y);
        rolled.Step(x, y, false);
    }
    saved = Snapshot(brain_rig_driver_brain(rolled.driver));
    for (uint64_t tick = kFrom + 1; tick <= kFrom + kWrong; ++tick)
        rolled.Step(9.0f, -4.0f, true); // the misprediction, with a drag
    brain_instance *brain = brain_rig_driver_brain(rolled.driver);
    CHECK(brain_restore(brain, saved.data(), saved.size()) == 1);
    CHECK(brain_tick_count(brain) == kFrom);
    const uint32_t pending = brain_pending_rig_resets(brain, nullptr, 0);
    CHECK(pending >= 1);
    brain_value spareWrite;
    // The restored state never wrote the spare input; the rig still holds
    // the abandoned drag until the resets are applied.
    CHECK(brain_get_last_rig_write(brain, rolled.spare, &spareWrite) == 0);
    CHECK(brain_rig_apply_pending_resets(rolled.rig, brain) == pending);
    rolled.engine.suppressEvents = true;
    for (uint64_t tick = kFrom + 1; tick <= kLast; ++tick) {
        float x, y;
        truth(tick, &x, &y);
        rolled.Step(x, y, false);
        CHECK(SameBits(Joints(rolled.rig), straightJoints[tick]));
    }
    CHECK(Snapshot(brain) == Snapshot(brain_rig_driver_brain(straight.driver)));
    std::printf("rollback: %u pending resets applied; replay matched the straight run\n", pending);
}

/// Rollback whose sensor answers come from the recording: the replayed
/// ticks take the recorded answers in place of asking the engine, which
/// now answers something else, and end where the straight run ended.
void
TestReplayedSensors(const std::vector<uint8_t> &rigBytes,
                    const std::vector<uint8_t> &brainBytes)
{
    const uint64_t kFrom = 6, kLast = 24;
    brain_rig *rig = brain_rig_open(rigBytes.data(), rigBytes.size(), nullptr);
    brain_program *program = brain_load(brainBytes.data(), brainBytes.size(), nullptr);
    Engine engine;
    const brain_host host = MakeHost(&engine);
    brain_rig_driver *driver =
        rig && program ? brain_rig_driver_create(rig, program, &host, 7, nullptr) : nullptr;
    CHECK(driver);
    if (!driver) {
        brain_program_free(program);
        brain_rig_close(rig);
        return;
    }
    brain_instance *brain = brain_rig_driver_brain(driver);
    const uint32_t move = brain_program_find_channel(program, "Move");
    CHECK(brain_rig_driver_evaluate(driver, nullptr) == 1);
    CHECK(brain_set_recording(brain, 1) == 1);
    std::vector<uint8_t> saved(brain_snapshot_max_size(brain, 0));
    std::vector<uint8_t> atLast;
    for (uint64_t tick = 1; tick <= kLast; ++tick) {
        const brain_value v = Float2(0.1f * float(tick % 4), 0.2f);
        CHECK(brain_push_input(brain, move, &v) == 1);
        CHECK(brain_rig_driver_step(driver, nullptr) == 1);
        if (tick == kFrom)
            saved.resize(brain_snapshot(brain, saved.data(), saved.size()));
    }
    atLast = Snapshot(brain);
    std::vector<brain_input_event> events(brain_recording_count(brain));
    CHECK(brain_read_recording(brain, 0, events.data(), events.size()) == events.size());
    size_t answers = 0;
    for (const brain_input_event &e : events)
        answers += e.kind == BRAIN_EVENT_SENSOR_ANSWER;
    CHECK(answers >= (kLast - kFrom) / 2);
    CHECK(brain_set_recording(brain, 0) == 1);

    // Back to tick kFrom, and replay with an engine that would now answer
    // nothing: the recorded answers are used, so the engine is not asked.
    CHECK(brain_restore(brain, saved.data(), saved.size()) == 1);
    brain_rig_apply_pending_resets(rig, brain);
    const int queriesBefore = engine.queries;
    for (uint64_t tick = kFrom + 1; tick <= kLast; ++tick) {
        CHECK(brain_replay_next_tick(brain, events.data(), events.size()) == 1);
        CHECK(brain_rig_driver_step(driver, nullptr) == 1);
    }
    CHECK(engine.queries == queriesBefore);
    CHECK(Snapshot(brain) == atLast);
    std::printf("replayed sensors: %zu recorded answers; the replay asked the engine "
                "nothing and matched\n",
                answers);
    brain_rig_driver_destroy(driver);
    brain_program_free(program);
    brain_rig_close(rig);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("usage: brainE2ERigCApiCompare <fixture dir>\n");
        return 2;
    }
    const std::string dir = argv[1];
    const std::vector<uint8_t> rig = Load(dir + "/ball.rigexec");
    const std::vector<uint8_t> rigOne = Load(dir + "/ball_one.rigexec");
    const std::vector<uint8_t> brain = Load(dir + "/ball.brainexec");
    const std::vector<uint8_t> example = Load(dir + "/example.brainexec");
    if (rig.empty() || rigOne.empty() || brain.empty() || example.empty())
        return 1;
    // The reference run uses the C++ reader, which needs the registry too.
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("registry: %s\n", error.c_str());
        return 1;
    }
    TestLoop(rig, brain);
    TestRollback(rig, brain);
    TestReplayedSensors(rig, brain);
    if (gFailures) {
        std::printf("brainE2ERigCApiCompare: %d failures\n", gFailures);
        return 1;
    }
    std::printf("brainE2ERigCApiCompare: all passed\n");
    return 0;
}
