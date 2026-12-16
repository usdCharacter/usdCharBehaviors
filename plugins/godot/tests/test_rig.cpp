// The real rig: usdRig's tutorial rolling ball, played by
// rigExec::RigExecRuntimeReader through RigRuntime, driven by a brain
// compiled against it. Checks the import-time pin check, the rig writes,
// the taps, the state machine fed by them, the window event, the joint
// poses through the pose bridge, rollback, and how much a step allocates
// with the real rig (reported; rigExec allocates).
#include "test_support.h"

#include "core/character_core.h"
#include "core/rig_runtime.h"

#include <cmath>
#include <cstring>

using namespace usdbrain;

namespace {

const char kRootJoint[] = "/BallAsset/Rig/Joints/Root";
const double kDegrees = 180.0 / 3.14159265358979323846;

struct Recorder final : EngineHooks {
    struct Call {
        uint64_t tick;
        uint32_t output;
        uint8_t phase;
    };
    void OnEvent(uint32_t output, uint8_t phase, const brain_value *, size_t) override
    {
        calls.push_back({tick + 1, output, phase});
    }
    void AfterStep(CharacterCore &core) override { tick = core.GetTickCount(); }
    void MoveCapsule(const float velocity[3], float) override
    {
        std::memcpy(capsule, velocity, sizeof(capsule));
    }
    uint64_t tick = 0;
    float capsule[3] = {0, 0, 0};
    std::vector<Call> calls;
};

} // namespace

TEST_SUITE(rig)
{
    const std::vector<uint8_t> rigBytes = test::LoadFixture("ball.rigexec");
    const std::vector<uint8_t> brainBytes = test::LoadFixture("ball.brainexec");
    const std::vector<uint8_t> mockBytes = test::LoadFixture("mock.brainexec");
    CHECK(!rigBytes.empty() && !brainBytes.empty() && !mockBytes.empty());
    if (rigBytes.empty() || brainBytes.empty() || mockBytes.empty())
        return;

    std::string error;
    // A file that is not a .rigexec is refused with the reader's reason.
    CHECK(!RigRuntime::Open(brainBytes.data(), brainBytes.size(), &error));
    CHECK(!error.empty());

    std::unique_ptr<RigRuntime> rig = RigRuntime::Open(rigBytes.data(), rigBytes.size(), &error);
    CHECK_MSG(rig != nullptr, "%s", error.c_str());
    if (!rig)
        return;
    CHECK(rig->GetInputCount() > 2);
    CHECK(rig->GetOpOutputCount() == 2);
    CHECK(rig->GetOpOutputName(0) == "roll" && rig->GetOpOutputName(1) == "movePosed");
    CHECK(rig->FindInput("/BallAsset/Rig/Controls/Move.avars:tx") != BRAIN_NONE);
    CHECK(rig->FindInput("/No/Such.input") == BRAIN_NONE);
    size_t root = BRAIN_NONE;
    for (size_t j = 0; j < rig->GetJointCount(); ++j)
        if (rig->GetJointPath(j) == kRootJoint)
            root = j;
    CHECK_MSG(root != BRAIN_NONE, "no %s among %zu joints", kRootJoint, rig->GetJointCount());

    // The import-time check: the ball brain was compiled against this rig;
    // the mock brain against another, and the message says so.
    const auto program = ProgramInfo::Load(brainBytes.data(), brainBytes.size(), &error);
    const auto mock = ProgramInfo::Load(mockBytes.data(), mockBytes.size(), &error);
    CHECK(program && mock);
    if (!program || !mock)
        return;
    CHECK(program->GetRigHash() == rig->GetTableHash());
    CHECK(program->GetRigexecFormat() == RigRuntime::GetFormatVersion());
    CHECK(program->GetRegistryAbi() == RigRuntime::GetRegistryAbi());
    CHECK(rig->CheckProgram(*program, &error));
    error.clear();
    CHECK(!rig->CheckProgram(*mock, &error));
    CHECK(!error.empty());
    std::printf("  a mismatched rig is refused with: %s\n", error.c_str());
    {
        auto other = RigRuntime::Open(rigBytes.data(), rigBytes.size(), &error);
        CHECK(!CharacterCore::Create(mock, std::move(other), nullptr, 1, &error));
    }

    // The loop. Move is held at (1, 0.25) from tick 3.
    Recorder hooks;
    auto core = CharacterCore::Create(program, std::move(rig), &hooks, program->GetSeed(), &error);
    CHECK_MSG(core != nullptr, "%s", error.c_str());
    if (!core)
        return;
    const uint32_t chMove = program->FindChannel("Move");
    const uint32_t ballPos = program->FindSlot("ball:pos");
    const uint32_t ballRoll = program->FindSlot("ball:roll");
    const uint32_t machine = program->FindMachine("Main");
    const uint32_t started = program->FindOutput("StartedRolling");
    const uint32_t rolling = program->GetStates().size() > 1 ? 1u : BRAIN_NONE;
    CHECK(program->GetStates()[1] == "Rolling");

    // The rest pose before any tick.
    CHECK(test::Near(core->GetCurrentPose()[root].origin[0], 0.0));

    std::vector<uint8_t> at2;
    for (int frame = 0; frame < 120; ++frame) {
        if (core->GetTickCount() == 2 && at2.empty())
            core->Snapshot(&at2);
        if (core->GetTickCount() >= 2)
            core->SetHeldInput(chMove, 0, MakeFloat2(1.0f, 0.25f));
        core->Advance(1.0 / 60.0);
    }
    CHECK(core->GetTickCount() == 60);
    CHECK(core->GetRigFailures() == 0);
    CHECK_MSG(!core->IsFailed(), "%s", core->GetLastError().c_str());

    // The rig followed: the Root joint is at the written (tx, ty).
    const Xform &rootPose = core->GetCurrentPose()[root];
    CHECK_MSG(test::Near(rootPose.origin[0], 1.0) && test::Near(rootPose.origin[1], 0.25) &&
                  test::Near(rootPose.origin[2], 0.0),
              "root at %f %f %f", rootPose.origin[0], rootPose.origin[1], rootPose.origin[2]);
    // The taps came back: the posed Move matrix's translation and the roll
    // in degrees.
    brain_value v;
    CHECK(brain_get_slot(core->GetBrain(), ballPos, &v) && test::Near(v.f[0], 1.0) &&
          test::Near(v.f[1], 0.25));
    CHECK(brain_get_slot(core->GetBrain(), ballRoll, &v) &&
          test::Near(v.f[0], -1.0 * kDegrees, 1e-3));
    // The machine reads the tap: Rolling.
    CHECK(brain_get_active_state(core->GetBrain(), machine) == rolling);
    // The window event opened once and closed 6 ticks (0.2 s) later.
    std::vector<Recorder::Call> startedCalls;
    for (const Recorder::Call &c : hooks.calls)
        if (c.output == started)
            startedCalls.push_back(c);
    CHECK(startedCalls.size() == 2);
    if (startedCalls.size() == 2) {
        CHECK(startedCalls[0].phase == BRAIN_PHASE_OPEN);
        CHECK(startedCalls[1].phase == BRAIN_PHASE_CLOSE);
        CHECK(startedCalls[1].tick - startedCalls[0].tick == 6);
    }
    // The capsule moved at maxSpeed along (x, z) = Move.
    CHECK(test::Near(hooks.capsule[0], 2.0 / std::sqrt(1.0625)) &&
          test::Near(hooks.capsule[2], 0.5 / std::sqrt(1.0625)));

    // A Z-up reading of the same rig maps (x, y, z) to (x, z, -y).
    core->SetRigSpace(RigSpace{UpAxis::Z, 1.0});
    CHECK(test::Near(core->GetCurrentPose()[root].origin[1], 0.0) &&
          test::Near(core->GetCurrentPose()[root].origin[2], -0.25));
    core->SetRigSpace(RigSpace{});

    // Rollback to tick 2. MoveTx/MoveTy are always active (Move starts at
    // (0, 0)), so tick 2 already held both inputs: nothing is queued for a
    // reset, and the resimulated ticks rewrite them.
    std::vector<uint8_t> at60;
    core->Snapshot(&at60);
    CHECK(core->Restore(at2.data(), at2.size()));
    CHECK(core->GetLastRestoreResets().empty());
    for (uint64_t t = 3; t <= 60; ++t)
        CHECK(core->Step());
    std::vector<uint8_t> again;
    core->Snapshot(&again);
    CHECK(again == at60);
    CHECK(test::Near(core->GetCurrentPose()[root].origin[0], 1.0));

    // How much one step allocates with the real rig: brain_tick and this
    // core allocate nothing (see rollbackAndDeterminism); the reader's
    // Execute and GetJointPoseMatrices do.
    for (int i = 0; i < 30; ++i)
        core->Step();
    test::StartCountingAllocations();
    for (int i = 0; i < 100; ++i)
        core->Step();
    const uint64_t allocations = test::StopCountingAllocations();
    std::printf("  real rig: %.1f allocations per step (rigExec Execute and "
                "GetJointPoseMatrices)\n",
                double(allocations) / 100.0);
}
