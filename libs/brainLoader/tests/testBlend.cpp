// examples/hero/hero_blend.usda: the spec's "Blended animation" table as a
// working brain. The walk/run blend space and the arm swing share a sync
// group; the blend space's parameter and rate follow the stick; an
// additive lean layer; ToJump pulses a real inertializer; and the direct
// manipulation options (a layer commit, pause while held). The compiled
// program is checked in detail and run in brainRuntime against a host that
// records what reaches each rig input of the rig table.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"

#include <cmath>
#include <map>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

// Host inputs of hero_blend_rig_table.json.
const uint32_t kCrouch = 0, kLocoLayer = 3, kLean = 4, kPose = 5,
               kWalkTime = 6, kWalkWeight = 7, kWalkParam = 8,
               kArmTime = 9, kArmWeight = 10, kTrigger = 11, kDuration = 12;
// Outputs, in authored order.
const uint32_t kWalkRun = 3, kArmSwing = 4, kLeanOut = 5;

class RecordingHost : public Host {
public:
    bool SetRigInput(uint32_t input, uint8_t kind, const void *data) override
    {
        double value = 0;
        if (kind == kHostKindDouble)
            value = *static_cast<const double *>(data);
        else if (kind == kHostKindFloat)
            value = *static_cast<const float *>(data);
        else if (kind == kHostKindInt)
            value = *static_cast<const int32_t *>(data);
        else
            value = 0;
        last[input] = value;
        kinds[input] = kind;
        ++writes[input];
        return true;
    }
    bool ResetRigInput(uint32_t input) override
    {
        last.erase(input);
        ++resets[input];
        return true;
    }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float[3], float) override {}
    void OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit) override
    {
        ++released;
        releasedInput = rigInput;
        releasedValue = value;
        releasedCommit = commit;
    }
    bool Has(uint32_t input) const { return last.count(input) != 0; }
    double Last(uint32_t input) const
    {
        const auto found = last.find(input);
        return found == last.end() ? -1e9 : found->second;
    }

    std::map<uint32_t, double> last;
    std::map<uint32_t, uint8_t> kinds;
    std::map<uint32_t, int> writes, resets;
    int released = 0;
    uint32_t releasedInput = kNone;
    Value releasedValue;
    ManipCommit releasedCommit = ManipCommit::None;
};

/// Runs \p program to a held drag in Jump and reports whether the
/// walk/run clip is still playing 20 ticks into the hold.
bool
WalkRunPlaysUnderAHold(const std::shared_ptr<Program> &program,
                       RecordingHost *host)
{
    std::string error;
    auto brain = Brain::Create(program, host, 0, &error);
    if (!brain)
        return false;
    for (int i = 0; i < 10; ++i) {
        brain->PushInput(0, 0, Value::Float2(0.5f, 0));
        brain->Tick();
    }
    brain->PushInput(1, 0, Value::Event(true));
    brain->Tick(); // into Jump: WalkRun starts fading out
    for (int i = 0; i < 20; ++i) {
        brain->PushDrag(kLocoLayer, Value::Float(0.25f), true);
        brain->Tick();
    }
    double seconds = 0;
    const bool playing = brain->GetClipTime(kWalkRun, &seconds);
    brain->PushDrag(kLocoLayer, Value::Float(0.25f), false);
    brain->Tick();
    return playing;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <hero_blend.usda> <hero_blend_rig_table.json>\n",
                    argv[0]);
        return 2;
    }
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    const std::unique_ptr<TableResolver> resolver =
        TableResolver::Open(argv[2], &error);
    CHECK(stage && resolver);
    if (!stage || !resolver)
        return loaderTest::Finish("brainLoaderBlend");

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded = LoadBrain(stage, SdfPath("/Hero/Brain"), resolver.get(),
                                  &desc, &diags, &paths);
    if (!loaded)
        loaderTest::Print(diags);
    CHECK(loaded);
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    CHECK_EQ(loaderTest::Count(diags, Severity::Warning), 1u); // brain:id
    auto program = std::make_shared<Program>();
    std::vector<LoadDiagnostic> compileDiags;
    CHECK(CompileBrain(desc, paths, program.get(), &compileDiags));
    if (!compileDiags.empty())
        loaderTest::Print(compileDiags);
    CHECK(compileDiags.empty()); // ToJump has its inertializer now
    const Program &p = *program;
    CHECK(ValidateProgram(p, &error));

    // --- the program ----------------------------------------------------
    CHECK(p.manipCommit == ManipCommit::Layer);
    CHECK_EQ(p.manipLayerInput, kPose);
    CHECK(p.manipPauseWhileHeld);
    CHECK(p.manipHeldSlot != kNone);
    CHECK_EQ(p.inertializers.size(), 1u);
    CHECK(p.inertializers[0].label == "/Hero/Rig/Inertialize/Body");
    CHECK_EQ(p.inertializers[0].triggerInput, kTrigger);
    CHECK_EQ(p.inertializers[0].triggerHostKind, kHostKindInt);
    CHECK_EQ(p.inertializers[0].durationInput, kDuration);
    CHECK_EQ(p.inertializers[0].durationHostKind, kHostKindDouble);
    CHECK(paths.inertializers ==
          std::vector<SdfPath>{SdfPath("/Hero/Brain.brain:inertializers")});
    CHECK(p.transitions[0].label == "Main/Ground/ToJump");
    CHECK(p.transitions[0].mode == BlendMode::Inertialize);
    CHECK(p.transitions[0].inertializers == std::vector<uint32_t>{0});
    CHECK(p.transitions[1].inertializers.empty()); // crossfade

    CHECK_EQ(p.outputs.size(), 6u);
    const OutputDef &walk = p.outputs[kWalkRun];
    CHECK(walk.label == "WalkRun" && walk.kind == OutputKind::LayerDrive);
    CHECK(!walk.always); // Ground's onEnter
    CHECK_EQ(walk.rigInput, kLocoLayer);
    CHECK_EQ(walk.clipTimeInput, kWalkTime);
    CHECK_EQ(walk.clipTimeHostKind, kHostKindDouble);
    CHECK_EQ(walk.clipWeightInput, kWalkWeight);
    CHECK_EQ(walk.clipParamInput, kWalkParam);
    CHECK_EQ(walk.clipParamInputY, kNone);
    CHECK(walk.clipLength == 1.0);
    CHECK(walk.rate.kind == RefKind::Wire); // the Cadence node
    CHECK(walk.param.kind == RefKind::Slot);
    CHECK(walk.loop == LoopMode::Loop);
    CHECK_EQ(walk.syncGroup, 0u);
    CHECK(walk.syncRole == SyncRole::Leader);
    const OutputDef &arm = p.outputs[kArmSwing];
    CHECK(arm.label == "ArmSwing");
    CHECK_EQ(arm.rigInput, kNone); // a clip drive without a layer
    CHECK_EQ(arm.clipTimeInput, kArmTime);
    CHECK_EQ(arm.clipWeightInput, kArmWeight);
    CHECK(arm.clipLength == 0.8);
    CHECK(arm.rate.kind == RefKind::None && arm.rateValue == 1.0f);
    CHECK_EQ(arm.syncGroup, 0u);
    CHECK(arm.syncRole == SyncRole::Follower);
    const OutputDef &lean = p.outputs[kLeanOut];
    CHECK(lean.label == "Lean" && lean.always);
    CHECK_EQ(lean.rigInput, kLean);
    CHECK_EQ(lean.clipTimeInput, kNone);
    CHECK(lean.rangeMin == -1.0f && lean.rangeMax == 1.0f);
    CHECK(p.states[0].onEnter == (std::vector<uint32_t>{kWalkRun, kArmSwing}));

    // --- run it ---------------------------------------------------------
    RecordingHost host;
    auto brain = Brain::Create(program, &host, 0, &error);
    if (!brain)
        std::printf("Brain::Create: %s\n", error.c_str());
    CHECK(brain);
    if (!brain)
        return loaderTest::Finish("brainLoaderBlend");
    const uint32_t chMove = 0, chJump = 1, player = 0;
    const uint32_t main = 0, ground = 0, jump = 1;

    // Half stick to the right: speed 0.5, lean 0.5, cadence 1.1.
    const float rate = 0.8f + (1.4f - 0.8f) * 0.5f;
    double walkBefore = 0;
    for (int tick = 0; tick < 30; ++tick) {
        CHECK(brain->PushInput(chMove, player, Value::Float2(0.5f, 0)));
        brain->Tick();
        if (tick == 0) {
            // The first tick a clip plays writes time 0.
            CHECK(host.Has(kWalkTime) && host.Last(kWalkTime) == 0.0);
            CHECK(host.Last(kArmTime) == 0.0);
        }
        if (tick == 29)
            walkBefore = host.Last(kWalkTime);
    }
    // Clip time advanced by the rate each tick, written to the rig table's
    // inputs as doubles.
    double walkTime = 0, armTime = 0;
    CHECK(brain->GetClipTime(kWalkRun, &walkTime));
    CHECK(brain->GetClipTime(kArmSwing, &armTime));
    CHECK(host.Last(kWalkTime) == walkTime);
    CHECK(host.Last(kArmTime) == armTime);
    CHECK_EQ(host.kinds[kWalkTime], kHostKindDouble);
    // The first two ticks the speed slot still holds the tick before's
    // value (slot writes land at the end of a tick); then the cadence
    // holds. Allow a tick's worth of slack for that.
    CHECK(std::fabs(walkTime - 29 * double(rate) / 60) < 2.0 / 60);
    // One shared phase: the follower is at the leader's fraction of its
    // own cycle.
    CHECK(std::fabs(armTime / 0.8 - walkTime / 1.0) < 1e-9);
    // The blend space's parameter is the speed; the drive's weight goes
    // to the clip's weight input and its layer.
    CHECK(std::fabs(host.Last(kWalkParam) - 0.5) < 1e-6);
    CHECK(std::fabs(host.Last(kWalkWeight) - 1.0) < 1e-6);
    CHECK(std::fabs(host.Last(kLocoLayer) - 1.0) < 1e-6);
    CHECK(std::fabs(host.Last(kArmWeight) - 0.5) < 1e-6);
    // The additive lean follows the stick's x.
    CHECK(std::fabs(host.Last(kLean) - 0.5) < 1e-6);
    CHECK(!host.Has(kCrouch));
    // One more tick: the walk's time moved by exactly the cadence.
    CHECK(brain->PushInput(chMove, player, Value::Float2(0.5f, 0)));
    brain->Tick();
    CHECK(std::fabs(host.Last(kWalkTime) - walkBefore - double(rate) / 60) <
          1e-9);

    // Jump: the inertialize transition switches at once and pulses Body.
    CHECK(!host.Has(kTrigger));
    CHECK(brain->PushInput(chJump, player, Value::Event(true)));
    brain->Tick();
    CHECK_EQ(brain->GetActiveState(main), jump);
    CHECK(!brain->IsBlending(main));
    CHECK(host.Has(kTrigger) && host.Last(kTrigger) == 1.0);
    CHECK_EQ(host.kinds[kTrigger], kHostKindInt);
    CHECK(host.Last(kDuration) == 6.0 / 60); // blendTime 0.1 s, 6 ticks
    // Held for the blend (6 ticks), then reset.
    for (int i = 0; i < 5; ++i) {
        brain->Tick();
        CHECK(host.Last(kTrigger) == 1.0);
    }
    brain->Tick();
    CHECK(!host.Has(kTrigger) && !host.Has(kDuration));
    CHECK(host.resets[kTrigger] >= 1);

    // A drag on the locomotion layer: released, the host is told, with the
    // authored commit.
    CHECK(brain->PushDrag(kLocoLayer, Value::Float(0.25f), true));
    brain->Tick();
    CHECK(brain->GetSlot(p.manipHeldSlot) == Value::Bool(true));
    CHECK(host.Last(kLocoLayer) == 0.25);
    CHECK(brain->PushDrag(kLocoLayer, Value::Float(0.25f), false));
    brain->Tick();
    CHECK_EQ(host.released, 1);
    CHECK_EQ(host.releasedInput, kLocoLayer);
    CHECK(host.releasedValue == Value::Float(0.25f));
    CHECK(host.releasedCommit == ManipCommit::Layer);
    CHECK_EQ(brain->GetActiveState(main), jump);
    (void)ground;

    // Pause while held: the walk/run drive, whose layer a drag holds,
    // stands still (its fade does not run, so its clip keeps playing);
    // without the option it fades out under the hold and stops.
    RecordingHost paused, running;
    CHECK(WalkRunPlaysUnderAHold(program, &paused));
    auto unpaused = std::make_shared<Program>(p);
    unpaused->manipPauseWhileHeld = false;
    CHECK(!WalkRunPlaysUnderAHold(unpaused, &running));
    CHECK_EQ(paused.released, 1);
    CHECK_EQ(running.released, 1);
    return loaderTest::Finish("brainLoaderBlend");
}
