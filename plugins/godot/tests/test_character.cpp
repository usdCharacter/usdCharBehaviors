// A full headless character through the core with a mock rig and mock
// engine callbacks: inputs, states, out channels, events and their
// windows, the capsule, sensors answered a tick late, taps, the brain's
// own matrix4d writes through the pose bridge, rollback with pending rig
// resets, determinism under different frame chopping, and no allocation
// per step after warm-up.
#include "test_support.h"

#include "core/character_core.h"
#include "core/values.h"

#include <cmath>
#include <cstring>
#include <memory>

using namespace usdbrain;

namespace {

/// A three-input rig: 0 matrix4d (the aim joint), 1 double (MoveX, which
/// becomes the Contact tap), 2 vec3d (the body joint's translation).
class MockRig final : public RigBackend {
public:
    size_t GetInputCount() const override { return 3; }
    bool Bind(const ProgramInfo &program, std::string *error) override
    {
        if (program.GetTaps().size() != 1) {
            *error = "the mock rig has one tap";
            return false;
        }
        return true;
    }
    bool SetInput(uint32_t input, uint8_t hostKind, const void *value) override
    {
        if (input >= 3)
            return false;
        set[input] = true;
        kind[input] = hostKind;
        std::memcpy(data[input], value, HostKindSize(hostKind));
        ++sets;
        return true;
    }
    bool ResetInput(uint32_t input) override
    {
        if (input >= 3)
            return false;
        set[input] = false;
        ++resets;
        return true;
    }
    void Commit() override { ++commits; }
    bool Evaluate() override
    {
        ++evaluations;
        contact = set[1] ? float(data[1][0]) : 0.0f;
        return true;
    }
    size_t FeedTaps(brain_instance *brain) override
    {
        const brain_value v = MakeFloat(contact);
        return brain_feed_tap(brain, 0, &v) ? 1 : 0;
    }
    size_t GetJointCount() const override { return 2; }
    const std::string &GetJointPath(size_t joint) const override { return paths[joint]; }
    bool ReadJointPoses(const RigSpace &space, Xform *out) override
    {
        static const double identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        out[0] = XformFromRig(set[0] && kind[0] == 4 ? data[0] : identity, space);
        double m[16];
        std::memcpy(m, identity, sizeof(m));
        if (set[2] && kind[2] == 6) {
            m[12] = data[2][0];
            m[13] = data[2][1];
            m[14] = data[2][2];
        }
        out[1] = XformFromRig(m, space);
        return true;
    }
    const std::string &GetLastError() const override { return error; }

    bool set[3] = {false, false, false};
    uint8_t kind[3] = {0, 0, 0};
    double data[3][16] = {};
    float contact = 0;
    int sets = 0, resets = 0, commits = 0, evaluations = 0;
    std::string paths[2] = {"/Mock/Joints/Aim", "/Mock/Joints/Body"};
    std::string error;
};

struct EventRecord {
    uint64_t tick;
    uint32_t output;
    uint8_t phase;
    size_t payloadCount;
    float payload0;
    bool operator==(const EventRecord &o) const
    {
        return tick == o.tick && output == o.output && phase == o.phase &&
               payloadCount == o.payloadCount && payload0 == o.payload0;
    }
};

/// The engine: inputs keyed to the tick about to run (so a run is a
/// function of ticks, not of frames), a body integrated from the capsule
/// velocity, an "enemy" at (3, 0, 0) for the proximity sensor.
class MockEngine final : public EngineHooks {
public:
    explicit MockEngine(const ProgramInfo &program)
    {
        chMove = program.FindChannel("Move");
        chJump = program.FindChannel("Jump");
        chAim = program.FindChannel("Aim");
        chPosition = program.FindChannel("Position");
        events.reserve(4096);
    }
    void BeforeTick(CharacterCore &core) override
    {
        const uint64_t next = core.GetTickCount() + 1;
        tick = next;
        if (next == 10)
            core.SetHeldInput(chMove, 0, MakeFloat2(1, 0));
        if (next == 40)
            core.SetHeldInput(chMove, 0, MakeFloat2(0, 0));
        if (next == 20)
            core.PushInput(chJump, 0, MakeEvent(true));
        if (next >= 25 && next < 30) {
            const float h = float(std::sqrt(0.5));
            core.PushInput(chAim, 0, MakeQuatf(0, h, 0, h)); // +90 about Y
        }
        core.PushInput(chPosition, 0, MakeFloat3(pos[0], pos[1], pos[2]));
    }
    void MoveCapsule(const float velocity[3], float dt) override
    {
        for (int k = 0; k < 3; ++k)
            vel[k] = velocity[k];
        lastDt = dt;
        ++capsuleCalls;
    }
    bool QuerySensor(uint32_t sensor, brain_value *result, float *confidence) override
    {
        ++queries;
        if (sensor != 0 || result->type != BRAIN_FLOAT)
            return false;
        const float dx = 3.0f - pos[0], dy = pos[1], dz = pos[2];
        result->f[0] = std::sqrt(dx * dx + dy * dy + dz * dz);
        *confidence = 1;
        lastAnswer = result->f[0];
        return true;
    }
    void OnEvent(uint32_t output, uint8_t phase, const brain_value *payload,
                 size_t count) override
    {
        events.push_back({tick, output, phase, count, count ? payload[0].f[0] : 0.0f});
    }
    void AfterStep(CharacterCore &core) override
    {
        for (int k = 0; k < 3; ++k)
            pos[k] += vel[k] * lastDt;
        if (recordSnapshots) {
            std::vector<uint8_t> snap;
            core.Snapshot(&snap);
            snapshots.push_back(std::move(snap));
        }
    }

    uint32_t chMove, chJump, chAim, chPosition;
    float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float lastDt = 0, lastAnswer = 0;
    int capsuleCalls = 0, queries = 0;
    uint64_t tick = 0; // the tick being run, set in BeforeTick
    std::vector<EventRecord> events;
    bool recordSnapshots = false;
    std::vector<std::vector<uint8_t>> snapshots;
};

std::shared_ptr<const ProgramInfo>
LoadMock()
{
    const std::vector<uint8_t> bytes = test::LoadFixture("mock.brainexec");
    if (bytes.empty())
        return nullptr;
    std::string error;
    auto program = ProgramInfo::Load(bytes.data(), bytes.size(), &error);
    CHECK_MSG(program != nullptr, "%s", error.c_str());
    return program;
}

struct Rig {
    std::shared_ptr<const ProgramInfo> program;
    MockRig *rig = nullptr;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<CharacterCore> core;
};

Rig
MakeCharacter(const std::shared_ptr<const ProgramInfo> &program)
{
    Rig r;
    r.program = program;
    auto rig = std::make_unique<MockRig>();
    r.rig = rig.get();
    r.engine = std::make_unique<MockEngine>(*program);
    std::string error;
    r.core = CharacterCore::Create(program, std::move(rig), r.engine.get(),
                                   program->GetSeed(), &error);
    CHECK_MSG(r.core != nullptr, "%s", error.c_str());
    return r;
}

std::string
ActiveState(const CharacterCore &core, uint32_t machine)
{
    const uint32_t state = brain_get_active_state(core.GetBrain(), machine);
    return state == BRAIN_NONE ? std::string("-") : core.GetProgram().GetStates()[state];
}

// Runs \p frames frames whose deltas cycle through \p deltas.
void
RunFrames(CharacterCore &core, const std::vector<double> &deltas, int frames)
{
    for (int f = 0; f < frames; ++f)
        core.Advance(deltas[size_t(f) % deltas.size()]);
}

} // namespace

TEST_SUITE(character)
{
    const auto program = LoadMock();
    if (!program)
        return;
    CHECK(program->GetTickRate() == 30.0);
    CHECK(!program->IsRigless());
    CHECK(program->GetEventOutputs().size() == 2);

    // Refusals at creation.
    {
        std::string error;
        CHECK(!CharacterCore::Create(program, nullptr, nullptr, 1, &error));
        CHECK(error.find("rig") != std::string::npos);
        CHECK(!CharacterCore::Create(nullptr, nullptr, nullptr, 1, &error));
    }

    Rig r = MakeCharacter(program);
    if (!r.core)
        return;
    CharacterCore &core = *r.core;
    MockEngine &engine = *r.engine;
    const uint32_t machine = program->FindMachine("Main");
    const uint32_t chMoving = program->FindChannel("Moving");
    const uint32_t nearSlot = program->FindSlot("near");
    const uint32_t contactSlot = program->FindSlot("contact");
    const uint32_t eventWindow = program->FindOutput("MovingWindow");
    const uint32_t eventJumped = program->FindOutput("Jumped");
    CHECK(machine != BRAIN_NONE && chMoving != BRAIN_NONE && nearSlot != BRAIN_NONE);
    CHECK(core.GetJointCount() == 2);
    CHECK(ActiveState(core, machine) == "Idle");

    // Physics at 60 Hz, brain at 30 Hz: 120 frames are 60 ticks.
    RunFrames(core, {1.0 / 60.0}, 18); // through tick 9
    CHECK(core.GetTickCount() == 9);
    CHECK(ActiveState(core, machine) == "Idle");
    RunFrames(core, {1.0 / 60.0}, 2); // tick 10: Move is held from tick 11
    CHECK(ActiveState(core, machine) == "Idle");
    RunFrames(core, {1.0 / 60.0}, 2); // tick 11
    CHECK(core.GetTickCount() == 11);
    CHECK(ActiveState(core, machine) == "Moving");
    brain_value out;
    CHECK(brain_get_out_channel(core.GetBrain(), chMoving, &out) && out.i == 1);

    // The capsule: Move (1, 0) at maxSpeed 2 is (2, 0, 0) m/s for a tick
    // of 1/30 s, every tick, including the zero velocity of the idle ones.
    CHECK(engine.capsuleCalls == 11);
    CHECK(test::Near(engine.vel[0], 2.0) && engine.vel[1] == 0 && engine.vel[2] == 0);
    CHECK(test::Near(engine.lastDt, 1.0 / 30.0));

    // The held Move set inside BeforeTick of tick 10 is first pushed on
    // tick 11 (held inputs go out before BeforeTick): the window event
    // opens on tick 11 and closes 3 ticks (0.1 s) later.
    RunFrames(core, {1.0 / 60.0}, 20); // through tick 21
    std::vector<EventRecord> windowCalls, jumped;
    for (const EventRecord &e : engine.events) {
        if (e.output == eventWindow)
            windowCalls.push_back(e);
        if (e.output == eventJumped)
            jumped.push_back(e);
    }
    CHECK(windowCalls.size() == 2);
    if (windowCalls.size() == 2) {
        CHECK(windowCalls[0].phase == BRAIN_PHASE_OPEN && windowCalls[0].tick == 11);
        CHECK(windowCalls[1].phase == BRAIN_PHASE_CLOSE && windowCalls[1].tick == 14);
        CHECK(windowCalls[0].payloadCount == 1);
    }
    // Jumped fired on tick 20 with the body position as payload.
    CHECK(jumped.size() == 1);
    if (jumped.size() == 1) {
        CHECK(jumped[0].phase == BRAIN_PHASE_FIRE && jumped[0].tick == 20);
        CHECK(jumped[0].payloadCount == 1 && jumped[0].payload0 > 0.5f);
    }

    // The sensor: period 3 ticks (10 Hz at 30 Hz); the answer of tick 21
    // lands in the slot on tick 22.
    CHECK(engine.queries == 7);
    const float answered = engine.lastAnswer;
    brain_value slot;
    CHECK(brain_get_slot(core.GetBrain(), nearSlot, &slot) && slot.f[0] != answered);
    RunFrames(core, {1.0 / 60.0}, 2); // tick 22
    CHECK(brain_get_slot(core.GetBrain(), nearSlot, &slot) && slot.f[0] == answered);

    // The tap: MoveX (1.0) went to rig input 1 and came back as Contact.
    CHECK(brain_get_slot(core.GetBrain(), contactSlot, &slot) && slot.f[0] == 1.0f);
    uint8_t kind = 0;
    const void *data = nullptr;
    CHECK(core.GetRigInputValue(1, &kind, &data) && kind == 0 &&
          *static_cast<const double *>(data) == 1.0);

    // The pose bridge reads the brain's own Quatf -> matrix4d write: +90
    // degrees about Y maps x to -z once converted to the engine's
    // convention.
    RunFrames(core, {1.0 / 60.0}, 8); // through tick 26
    {
        const Xform &aim = core.GetCurrentPose()[0];
        const float px[3] = {1, 0, 0};
        float o[3];
        TransformPoint(aim, px, o);
        CHECK_MSG(test::Near(o[0], 0) && test::Near(o[1], 0) && test::Near(o[2], -1),
                  "x maps to %f %f %f", o[0], o[1], o[2]);
        // The body joint follows Position (a vec3d input).
        const Xform &body = core.GetCurrentPose()[1];
        CHECK(body.origin[0] > 0.5f);
        // Interpolation between the last two steps.
        const Xform mid = core.InterpolateJoint(1, 0.5f);
        const float expect =
            0.5f * (core.GetPreviousPose()[1].origin[0] + core.GetCurrentPose()[1].origin[0]);
        CHECK(test::Near(mid.origin[0], expect, 1e-5));
    }

    // Back to Idle when Move is released (tick 40).
    RunFrames(core, {1.0 / 60.0}, 30); // through tick 41
    CHECK(core.GetTickCount() == 41);
    CHECK(ActiveState(core, machine) == "Idle");
    CHECK(brain_get_out_channel(core.GetBrain(), chMoving, &out) && out.i == 0);
    CHECK(!core.IsFailed());
}

namespace {

// Ticks 1..\p ticks with deltas cycling through \p deltas; returns the
// snapshot after each tick and the event log.
void
RecordRun(const std::shared_ptr<const ProgramInfo> &program, const std::vector<double> &deltas,
          uint64_t ticks, std::vector<std::vector<uint8_t>> *snapshots,
          std::vector<EventRecord> *events)
{
    Rig r = MakeCharacter(program);
    if (!r.core)
        return;
    r.engine->recordSnapshots = true;
    size_t f = 0;
    while (r.core->GetTickCount() < ticks)
        r.core->Advance(deltas[f++ % deltas.size()]);
    snapshots->assign(r.engine->snapshots.begin(), r.engine->snapshots.begin() + long(ticks));
    *events = r.engine->events;
    while (!events->empty() && events->back().tick > ticks)
        events->pop_back();
}

} // namespace

TEST_SUITE(rollbackAndDeterminism)
{
    const auto program = LoadMock();
    if (!program)
        return;

    // Determinism: the same ticks give the same snapshots and events
    // whatever the frame chopping (physics 60, 30, 144 Hz and an irregular
    // pattern of power-of-two fractions of a step).
    const uint64_t kTicks = 60;
    std::vector<std::vector<uint8_t>> base, other;
    std::vector<EventRecord> baseEvents, otherEvents;
    RecordRun(program, {1.0 / 60.0}, kTicks, &base, &baseEvents);
    CHECK(base.size() == kTicks);
    const std::vector<std::vector<double>> choppings = {
        {1.0 / 30.0},
        {1.0 / 144.0},
        {0.25 / 30.0, 0.5 / 30.0, 1.25 / 30.0, 2.0 / 30.0, 0.0},
        {3.5 / 30.0, 0.125 / 30.0, 0.375 / 30.0}};
    for (size_t c = 0; c < choppings.size(); ++c) {
        RecordRun(program, choppings[c], kTicks, &other, &otherEvents);
        CHECK_MSG(other == base, "chopping %zu: snapshots differ", c);
        CHECK_MSG(otherEvents == baseEvents, "chopping %zu: events differ", c);
    }

    // Rollback: snapshot on tick 5 (Idle; MoveX never written), run into
    // Moving (MoveX writes rig input 1), restore. Input 1 is queued for a
    // reset, which Restore applies to the rig at once; resimulating gives
    // the original snapshots again.
    {
        Rig r = MakeCharacter(program);
        if (!r.core)
            return;
        CharacterCore &core = *r.core;
        while (core.GetTickCount() < 5)
            core.Advance(1.0 / 30.0);
        std::vector<uint8_t> at5;
        CHECK(core.Snapshot(&at5) > 0);
        const MockEngine saved = *r.engine;
        while (core.GetTickCount() < 15)
            core.Advance(1.0 / 30.0);
        std::vector<uint8_t> at15;
        core.Snapshot(&at15);
        CHECK(r.rig->set[1]);
        const int resetsBefore = r.rig->resets;
        const int commitsBefore = r.rig->commits;

        std::vector<uint8_t> damaged = at5;
        damaged[damaged.size() / 2] ^= 0x40;
        CHECK(!core.Restore(damaged.data(), damaged.size()));
        CHECK(core.GetTickCount() == 15);

        CHECK(core.Restore(at5.data(), at5.size()));
        CHECK(core.GetTickCount() == 5);
        CHECK(core.GetLastRestoreResets() == std::vector<uint32_t>{1});
        CHECK(r.rig->resets == resetsBefore + 1 && !r.rig->set[1]);
        CHECK(r.rig->commits == commitsBefore + 1);
        uint8_t kind = 0;
        CHECK(!core.GetRigInputValue(1, &kind, nullptr));
        // No interpolation across the rollback.
        CHECK(std::memcmp(core.GetPreviousPose(), core.GetCurrentPose(),
                          sizeof(Xform) * core.GetJointCount()) == 0);

        // Resimulate with the engine state of tick 5. Held inputs are the
        // engine's, not part of a snapshot: none were held on tick 5.
        core.ClearHeldInputs();
        r.engine->pos[0] = saved.pos[0];
        r.engine->pos[1] = saved.pos[1];
        r.engine->pos[2] = saved.pos[2];
        for (int k = 0; k < 3; ++k)
            r.engine->vel[k] = saved.vel[k];
        for (uint64_t t = 6; t <= 15; ++t)
            CHECK(core.Step());
        std::vector<uint8_t> again;
        core.Snapshot(&again);
        CHECK(again == at15);
        CHECK(r.rig->set[1]);
    }

    // No allocation per step after warm-up, with bindings, held inputs,
    // pushes, events, sensors, taps and the capsule all active.
    {
        Rig r = MakeCharacter(program);
        if (!r.core)
            return;
        CharacterCore &core = *r.core;
        InputBindings &bindings = core.GetBindings();
        const uint32_t jump = bindings.InternAction("jump");
        const uint32_t l = bindings.InternAction("l"), rr = bindings.InternAction("r"),
                       f = bindings.InternAction("f"), b = bindings.InternAction("b");
        const uint32_t four[4] = {l, rr, b, f};
        const uint32_t one[1] = {jump};
        std::string error;
        CHECK(bindings.Bind(program.operator*(), program->FindChannel("Jump"), 1,
                            BindMode::Press, one, 1, 0, &error));
        CHECK(bindings.Bind(*program, program->FindChannel("Move"), 1, BindMode::Vector, four,
                            4, 0.2f, &error));
        r.engine->events.reserve(100000);
        const auto frame = [&](int i) {
            ActionSample *s = bindings.GetSamples();
            s[jump].justPressed = (i % 17) == 0;
            s[jump].pressed = (i % 17) < 3;
            s[rr].rawStrength = (i % 50) < 25 ? 1.0f : 0.0f;
            s[f].rawStrength = (i % 40) < 10 ? 0.7f : 0.0f;
            core.Advance(1.0 / 60.0);
        };
        for (int i = 0; i < 240; ++i)
            frame(i);
        const uint64_t eventsBefore = r.engine->events.size();
        test::StartCountingAllocations();
        for (int i = 240; i < 1440; ++i)
            frame(i);
        const uint64_t allocations = test::StopCountingAllocations();
        CHECK_MSG(allocations == 0, "%llu allocations in 600 steps",
                  (unsigned long long)allocations);
        CHECK(r.engine->events.size() > eventsBefore); // events did fire
        CHECK(core.GetTickCount() == 720);
        std::printf("  600 steps after warm-up: %llu allocations, %zu events, queue grew %llu "
                    "times during warm-up\n",
                    (unsigned long long)allocations, r.engine->events.size() - eventsBefore,
                    (unsigned long long)core.GetQueueGrowths());
    }
}
