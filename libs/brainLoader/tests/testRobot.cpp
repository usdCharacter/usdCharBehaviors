// examples/robot end to end: the authored Safety and HardwareBridge to a
// .brainexec with limits, joints and axes; the program run in brainRuntime;
// and a brainRobot JointLoop built from it and stepped with synthetic
// measurements: targets held inside the limits, the velocity capped, the
// watchdog tripping when publishing stops.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/descText.h"
#include "brainLoader/rigResolver.h"
#include "brainRobot/jointLoop.h"
#include "brainRuntime/runtime.h"

#include <cmath>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

const double kDegree = 3.14159265358979323846 / 180.0;

bool
Near(double a, double b, double tolerance = 1e-9)
{
    return std::fabs(a - b) <= tolerance;
}

class NullHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float[3], float) override {}
};

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <g1_safety.usda> <g1_rig_table.json>\n", argv[0]);
        return 2;
    }
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    const std::unique_ptr<TableResolver> resolver =
        TableResolver::Open(argv[2], &error);
    CHECK(stage && resolver);
    if (!stage || !resolver)
        return loaderTest::Finish("brainLoaderRobot");

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded = LoadBrain(stage, SdfPath("/G1/Brain"), resolver.get(),
                                  &desc, &diags, &paths);
    if (!loaded)
        loaderTest::Print(diags);
    CHECK(loaded);
    // brain:id is the one thing not carried.
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    CHECK_EQ(loaderTest::Count(diags, Severity::Warning), 1u);
    CHECK(loaderTest::Has(diags, Severity::Warning, "id-not-compiled"));

    // --- the description ----------------------------------------------
    CHECK(desc.innerRate == 1000);
    CHECK_EQ(desc.rigJointCount, 3u);
    CHECK(desc.upAxis == UpAxis::Z && desc.metersPerUnit == 1);
    CHECK_EQ(desc.outputs.size(), 3u);
    CHECK(desc.outputs[2].label == "AnkleTarget");
    CHECK_EQ(desc.outputs[2].rigInput, 2u);
    CHECK_EQ(desc.safeties.size(), 1u);
    const SafetyDesc &s = desc.safeties[0];
    CHECK(s.label == "Safety");
    CHECK(s.guards == (std::vector<uint32_t>{0, 1, 2}));
    CHECK(s.maxVelocity == 1.2 && s.maxTorque == 0 && s.watchdog == 0.05);
    CHECK(!s.estop && s.onTrip == OnTrip::Damp);
    // Degrees on the joint prims, radians in the program, bridge order.
    CHECK_EQ(s.lowerLimits.size(), 3u);
    CHECK_EQ(s.upperLimits.size(), 3u);
    if (s.lowerLimits.size() == 3 && s.upperLimits.size() == 3) {
        CHECK(Near(s.lowerLimits[0], -145 * kDegree));
        CHECK(Near(s.upperLimits[0], 164 * kDegree));
        CHECK(Near(s.lowerLimits[1], -5 * kDegree));
        CHECK(Near(s.upperLimits[1], 165 * kDegree));
        CHECK(Near(s.lowerLimits[2], -50 * kDegree));
        CHECK(Near(s.upperLimits[2], 30 * kDegree));
    }
    CHECK(paths.safeties == std::vector<SdfPath>{SdfPath("/G1/Brain/Safety")});
    CHECK_EQ(desc.bridges.size(), 1u);
    const BridgeDesc &b = desc.bridges[0];
    CHECK(b.label == "Ros2" && b.kind == BridgeKind::Ros2Control);
    CHECK(b.safety == 0 && b.rate == 1000);
    CHECK_EQ(b.joints.size(), 3u);
    if (b.joints.size() == 3) {
        const BridgeJointDef &hip = b.joints[0], &knee = b.joints[1],
                             &ankle = b.joints[2];
        CHECK(hip.source == JointSource::PoseMatrix);
        CHECK(hip.index == 1 && hip.parent == 0); // under Pelvis_jnt
        CHECK(hip.rigJoint == "/G1/Rig/Pelvis_jnt/LHip_jnt");
        CHECK(hip.hardwareJoint == "left_hip_pitch_joint");
        CHECK(hip.axis[0] == 0 && hip.axis[1] == 1 && hip.axis[2] == 0);
        CHECK(knee.source == JointSource::PoseMatrix);
        CHECK(knee.index == 2 && knee.parent == 1);
        CHECK(knee.hardwareJoint == "left_knee_joint");
        CHECK(ankle.source == JointSource::RigInput);
        CHECK(ankle.index == 2 && ankle.parent == kNone);
        CHECK(ankle.hardwareJoint == "left_ankle_pitch_joint");
    }

    // --- compiled, through the file format -----------------------------
    Program compiled;
    std::vector<LoadDiagnostic> compileDiags;
    CHECK(CompileBrain(desc, paths, &compiled, &compileDiags));
    if (!compileDiags.empty())
        loaderTest::Print(compileDiags);
    CHECK(compileDiags.empty()); // innerRate matches the bridge's rate
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(compiled, &bytes, &error));
    auto program = std::make_shared<Program>();
    CHECK(ReadProgram(bytes.data(), bytes.size(), program.get(), &error));
    CHECK(ProgramToText(*program) == ProgramToText(compiled));
    CHECK_EQ(program->safeties.size(), 1u);
    CHECK_EQ(program->bridges.size(), 1u);
    CHECK(program->innerRate == 1000);
    CHECK(program->upAxis == UpAxis::Z);

    // --- the brain writes the ankle; the bridge reads it back ----------
    NullHost host;
    auto brain = Brain::Create(program, &host, program->seed, &error);
    if (!brain)
        std::printf("Brain::Create: %s\n", error.c_str());
    CHECK(brain);
    if (!brain)
        return loaderTest::Finish("brainLoaderRobot");
    const uint32_t ankleChannel = 2, planner = 0;
    CHECK(program->channels[ankleChannel].label == "AnklePitch");
    CHECK(brain->PushInput(ankleChannel, planner, Value::Float(0.3f)));
    brain->Tick();
    Value ankle;
    CHECK(brain->GetLastRigWrite(2, &ankle));
    CHECK(ankle.f[0] == 0.3f);

    // --- the joint loop --------------------------------------------------
    auto loop = JointLoop::Create(*program, 0, &error);
    if (!loop)
        std::printf("JointLoop::Create: %s\n", error.c_str());
    CHECK(loop);
    if (!loop)
        return loaderTest::Finish("brainLoaderRobot");
    CHECK_EQ(loop->GetJointCount(), 3u);
    CHECK(loop->GetRate() == 1000);
    CHECK(Near(loop->GetTargetPeriod(), 1.0 / 50));
    CHECK(Near(loop->GetUpperLimit(0), 164 * kDegree));
    CHECK(Near(loop->GetLowerLimit(2), -50 * kDegree));
    CHECK(loop->GetMaxVelocity() == 1.2 && loop->GetWatchdog() == 0.05);
    CHECK(loop->GetOnTrip() == OnTrip::Damp);

    const double dt = 1.0 / loop->GetRate();
    double measured[3] = {0, 0, 0}, position[3], velocity[3], effort[3];
    JointMode mode[3];
    JointFeedback feedback;
    feedback.position = measured;
    JointCommands commands{position, velocity, effort, mode};
    // Waiting: holds where it was measured.
    CHECK(loop->Step(dt, feedback, commands, 3) == TripReason::None);
    CHECK(mode[0] == JointMode::Hold && position[0] == 0);

    // Targets: the hip far past its upper limit, the knee inside, the
    // ankle as the brain wrote it. Published every brain tick (20 steps).
    double previous[3] = {0, 0, 0};
    bool capped = true, inside = true;
    for (uint64_t tick = 1; tick <= 200; ++tick) {
        double targets[3] = {4.0, 1.0, double(ankle.f[0])};
        CHECK(loop->PublishTargets(tick, targets, 3));
        for (int step = 0; step < 20; ++step) {
            CHECK(loop->Step(dt, feedback, commands, 3) == TripReason::None);
            for (int j = 0; j < 3; ++j) {
                capped = capped &&
                         std::fabs(position[j] - previous[j]) <=
                             1.2 * dt * (1 + 1e-12) &&
                         std::fabs(velocity[j]) <= 1.2 * (1 + 1e-12);
                inside = inside && position[j] >= loop->GetLowerLimit(j) &&
                         position[j] <= loop->GetUpperLimit(j);
                previous[j] = position[j];
                measured[j] = position[j];
            }
        }
    }
    CHECK(capped);
    CHECK(inside);
    CHECK(mode[0] == JointMode::Position);
    CHECK(Near(position[0], 164 * kDegree)); // clamped at the limit
    CHECK(Near(position[1], 1.0));           // reached
    CHECK(Near(position[2], 0.3f, 1e-6));    // the brain's write

    // Publishing stops: the watchdog (0.05 s) trips, and onTrip damps.
    TripReason trip = TripReason::None;
    for (int step = 0; step < 100 && trip == TripReason::None; ++step)
        trip = loop->Step(dt, feedback, commands, 3);
    CHECK(trip == TripReason::Watchdog);
    CHECK(loop->IsTripped());
    CHECK(mode[0] == JointMode::Damp && velocity[0] == 0);
    return loaderTest::Finish("brainLoaderRobot");
}
