// The full headless loop through brain_rig_c, the usdBrain package's rig
// bridge, as the Unreal plugin runs it, against the real rolling-ball rig:
//
//   brain_rig_open / brain_rig_driver_create   (the importer's checks)
//   brain_push_input_from                      (the channel adapter)
//   brain_rig_driver_step                      (tick, rig Execute, taps)
//   brain_rig_joint_pose_matrices              (the pose bridge)
//   move_capsule / emit_event / query_sensor   (the other bridges)
//
// Every tick is compared bit for bit with the same loop run through the
// C++ libraries directly (brain::Brain, brain::RigHost, TapReader), the
// path tests/brainE2ERig.cpp verifies. Then rollback, the rig-pin
// refusals, and determinism of the fixed-step clock whatever the frames.
//
// usage: testShim <fixture dir>
#include "brain_rig_c.h"

#include "BrainCoreBasis.h"
#include "BrainCoreClock.h"

#include "brainBinary/binary.h"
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

bool
Contains(const char *text, const char *part)
{
    return text && std::strstr(text, part) != nullptr;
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
    std::vector<double> joints;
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
    CHECK(brain && taps);
    if (!brain || !taps)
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
TestTables(const std::vector<uint8_t> &rigBytes)
{
    char *error = nullptr;
    CHECK(brain_rig_api_version() == BRAIN_RIG_C_API_VERSION);
    CHECK(brain_api_version() == BRAIN_C_API_VERSION);
    CHECK(brain_rig_open(nullptr, 0, &error) == nullptr && error);
    brain_free_string(error);
    const uint8_t junk[16] = {1, 2, 3};
    CHECK(brain_rig_open(junk, sizeof(junk), &error) == nullptr && Contains(error, "rigexec"));
    brain_free_string(error);

    brain_rig *rig = brain_rig_open(rigBytes.data(), rigBytes.size(), &error);
    CHECK(rig && !error);
    if (!rig)
        return;
    CHECK(brain_rig_host_input_count(rig) > 2);
    const uint32_t tx = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:tx");
    CHECK(tx != BRAIN_NONE);
    CHECK(brain_rig_host_input_kind(rig, tx) == 0);
    CHECK(std::strcmp(brain_rig_host_input_name(rig, tx), "/BallAsset/Rig/Controls/Move.avars:tx") == 0);
    CHECK(brain_rig_find_host_input(rig, "/nope") == BRAIN_NONE);
    CHECK(brain_rig_host_input_name(rig, 100000) == nullptr);
    CHECK(brain_rig_host_input_kind(rig, 100000) == 0xff);
    CHECK(brain_rig_op_output_count(rig) == 2);
    CHECK(std::strcmp(brain_rig_op_output_name(rig, 0), "roll") == 0);
    CHECK(std::strcmp(brain_rig_op_output_name(rig, 1), "movePosed") == 0);
    CHECK(brain_rig_table_hash(rig) != 0);

    const uint32_t joints = brain_rig_joint_count(rig);
    CHECK(joints > 0);
    bool sawRoot = false;
    for (uint32_t j = 0; j < joints; ++j) {
        const std::string path = brain_rig_joint_path(rig, j);
        if (path == "/BallAsset/Rig/Joints/Root") {
            sawRoot = true;
            CHECK(brain_rig_joint_parent(rig, j) == BRAIN_NONE);
        }
        const uint32_t parent = brain_rig_joint_parent(rig, j);
        if (parent != BRAIN_NONE) {
            const std::string parentPath = brain_rig_joint_path(rig, parent);
            CHECK(path.compare(0, parentPath.size() + 1, parentPath + "/") == 0);
        }
    }
    CHECK(sawRoot);
    std::vector<double> rest(size_t(joints) * 16);
    CHECK(brain_rig_joint_rest_matrices_d(rig, rest.data(), joints) == joints);
    CHECK(brain_rig_joint_pose_matrices_d(rig, nullptr, 0) == joints);
    CHECK(brain_rig_execute(rig, &error) == 1 && !error);
    std::printf("tables: %u host inputs, %u op outputs, %u joints\n",
                brain_rig_host_input_count(rig), brain_rig_op_output_count(rig), joints);
    brain_rig_close(rig);
}

void
TestRigPin(const std::vector<uint8_t> &rigBytes, const std::vector<uint8_t> &otherRigBytes,
           const std::vector<uint8_t> &brainBytes, const std::vector<uint8_t> &exampleBytes)
{
    char *error = nullptr;
    brain_rig *rig = brain_rig_open(rigBytes.data(), rigBytes.size(), nullptr);
    brain_rig *other = brain_rig_open(otherRigBytes.data(), otherRigBytes.size(), nullptr);
    brain_program *program = brain_load(brainBytes.data(), brainBytes.size(), nullptr);
    brain_program *example = brain_load(exampleBytes.data(), exampleBytes.size(), nullptr);
    CHECK(rig && other && program && example);
    if (!rig || !other || !program || !example)
        return;
    CHECK(brain_rig_table_hash(rig) == brain_program_rig_hash(program));
    CHECK(brain_program_rigexec_format(program) == brain_rig_rigexec_format());
    CHECK(brain_program_registry_abi(program) == brain_rig_registry_abi());
    CHECK(brain_rig_check_program(rig, program, &error) == 1 && !error);
    CHECK(brain_rig_check_program(other, program, &error) == 0 && Contains(error, "recompile"));
    brain_free_string(error);
    CHECK(brain_rig_check_program(rig, example, &error) == 0 && error);
    brain_free_string(error);
    CHECK(brain_rig_check_program(nullptr, program, &error) == 0 && error);
    brain_free_string(error);

    Engine engine;
    const brain_host host = MakeHost(&engine);
    CHECK(brain_rig_driver_create(other, program, &host, 0, &error) == nullptr &&
          Contains(error, "recompile"));
    brain_free_string(error);
    CHECK(brain_rig_driver_create(rig, example, &host, 0, &error) == nullptr && error);
    brain_free_string(error);
    const uint8_t junk[8] = {0};
    CHECK(brain_load(junk, sizeof(junk), &error) == nullptr && error);
    brain_free_string(error);
    brain_host zero;
    std::memset(&zero, 0, sizeof(zero));
    CHECK(brain_rig_driver_create(rig, program, &zero, 0, &error) == nullptr &&
          Contains(error, "struct_size"));
    brain_free_string(error);
    brain_program_free(example);
    brain_program_free(program);
    brain_rig_close(other);
    brain_rig_close(rig);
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
        CHECK(joints.size() == reference[tick].joints.size() &&
              std::memcmp(joints.data(), reference[tick].joints.data(),
                          joints.size() * sizeof(double)) == 0);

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
    std::printf("loop: %d ticks matched the C++ run; %d capsule calls, %d events, %d sensor "
                "queries\n",
                int(kLastTick), engine.capsuleCalls, engine.events, engine.queries);

    // Basis conversion of a real joint matrix: the stage is Y-up in metres
    // here by assumption; Unreal gets (x, z, y) * 100.
    {
        const std::vector<double> joints = Joints(rig);
        UsdBrainCore::FConvention convention;
        convention.UpAxis = UsdBrainCore::EUpAxis::Y;
        convention.MetersPerUnit = 1.0;
        const UsdBrainCore::FBasis basis(convention);
        std::vector<UsdBrainCore::Xform> converted(brain_rig_joint_count(rig));
        basis.JointsToUnreal(joints.data(), brain_rig_joint_count(rig), converted.data());
        for (uint32_t j = 0; j < converted.size(); ++j) {
            const double *m = &joints[size_t(j) * 16];
            CHECK(std::fabs(converted[j].Translation[0] - 100.0 * m[12]) < 1e-9);
            CHECK(std::fabs(converted[j].Translation[1] - 100.0 * m[14]) < 1e-9);
            CHECK(std::fabs(converted[j].Translation[2] - 100.0 * m[13]) < 1e-9);
        }
    }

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
    CHECK(brain_rig_apply_pending_resets(rolled.rig, brain) == pending);
    rolled.engine.suppressEvents = true;
    for (uint64_t tick = kFrom + 1; tick <= kLast; ++tick) {
        float x, y;
        truth(tick, &x, &y);
        rolled.Step(x, y, false);
        const std::vector<double> joints = Joints(rolled.rig);
        CHECK(joints.size() == straightJoints[tick].size() &&
              std::memcmp(joints.data(), straightJoints[tick].data(),
                          joints.size() * sizeof(double)) == 0);
    }
    CHECK(Snapshot(brain) == Snapshot(brain_rig_driver_brain(straight.driver)));
    std::printf("rollback: %u pending resets applied; replay matched the straight run\n", pending);
}

/// The same steps whatever the frame times: inputs are a function of the
/// step index, and the clock decides only how many steps a frame runs.
void
TestFrameChopping(const std::vector<uint8_t> &rigBytes, const std::vector<uint8_t> &brainBytes)
{
    const uint64_t kSteps = 90;
    struct Result {
        std::vector<std::vector<double>> joints;
        std::vector<uint8_t> snapshot;
        uint64_t frames = 0;
    };
    const auto run = [&](const std::vector<double> &frameTimes) {
        Result result;
        brain_rig *rig = brain_rig_open(rigBytes.data(), rigBytes.size(), nullptr);
        Engine engine;
        const brain_host host = MakeHost(&engine);
        brain_program *program = brain_load(brainBytes.data(), brainBytes.size(), nullptr);
        brain_rig_driver *driver =
            rig && program ? brain_rig_driver_create(rig, program, &host,
                                                     brain_program_seed(program), nullptr)
                           : nullptr;
        CHECK(driver);
        if (!driver) {
            brain_program_free(program);
            brain_rig_close(rig);
            return result;
        }
        brain_instance *brain = brain_rig_driver_brain(driver);
        const uint32_t move = brain_program_find_channel(program, "Move");
        brain_rig_driver_evaluate(driver, nullptr);
        UsdBrainCore::FFixedStepClock clock;
        clock.Configure(brain_program_tick_rate(program), 1000);
        uint64_t step = 0;
        for (size_t frame = 0; step < kSteps; ++frame) {
            const uint32_t steps = clock.Advance(frameTimes[frame % frameTimes.size()]);
            ++result.frames;
            for (uint32_t s = 0; s < steps && step < kSteps; ++s) {
                ++step;
                const brain_value v = Float2(std::sin(0.1f * float(step)) * 2.0f, 0.05f * float(step % 7));
                brain_push_input(brain, move, &v);
                CHECK(brain_rig_driver_step(driver, nullptr) == 1);
                result.joints.push_back(Joints(rig));
            }
        }
        result.snapshot = Snapshot(brain);
        brain_rig_driver_destroy(driver);
        brain_program_free(program);
        brain_rig_close(rig);
        return result;
    };
    const Result at60 = run({1.0 / 60.0});
    const Result at144 = run({1.0 / 144.0});
    const Result at30 = run({1.0 / 30.0});
    const Result jitter = run({0.017, 0.033, 0.005, 0.25, 0.0001, 0.011});
    CHECK(at60.frames == kSteps); // one step per frame at the tick rate
    for (const Result *other : {&at144, &at30, &jitter}) {
        CHECK(other->snapshot == at60.snapshot);
        CHECK(other->joints == at60.joints);
    }
    std::printf("frame chopping: %llu steps identical at 60, 144, 30 Hz and jittered frames "
                "(%llu, %llu, %llu, %llu frames)\n",
                (unsigned long long)kSteps, (unsigned long long)at60.frames,
                (unsigned long long)at144.frames, (unsigned long long)at30.frames,
                (unsigned long long)jitter.frames);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("usage: testShim <fixture dir>\n");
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
    TestTables(rig);
    TestRigPin(rig, rigOne, brain, example);
    TestLoop(rig, brain);
    TestRollback(rig, brain);
    TestFrameChopping(rig, brain);
    if (gFailures) {
        std::printf("testShim: %d failures\n", gFailures);
        return 1;
    }
    std::printf("testShim: all passed\n");
    return 0;
}
