// The determinism rule in the DCC: a live session (channel pushes, taps,
// a held drag with a release blend) records its per-tick input history,
// and replaying it on a fresh SceneBrain over a fresh stage reproduces the
// states, slots, rig writes, interactive overrides and evaluated poses bit
// for bit. Two identical live sessions agree too.

#include "sceneTestSupport.h"

#include "brainScene/sceneBrain.h"

#include "rigExec/api/rigEvaluator.h"
#include "rigExec/internal/valueAddress.h"

#include <cstring>

using namespace sceneTest;
PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const SdfPath kTx("/IkAsset/Rig/Controls/HandIK.avars:tx");
constexpr int kTicks = 30;

struct Frame {
    uint64_t tick = 0;
    uint32_t state = brain::kNone;
    std::vector<brain::Value> slots;
    bool wrote = false;
    brain::Value write;
    std::vector<rigExec::RigExecValueOverride> overrides;
    std::vector<GfMatrix4d> joints;
    double reach = 0;
};

Frame
Capture(brainScene::SceneBrain &scene)
{
    Frame f;
    brain::Brain &b = scene.GetBrain();
    f.tick = b.GetTick();
    f.state = b.GetActiveState(0);
    for (uint32_t s = 0; s < scene.GetProgram().slots.size(); ++s)
        f.slots.push_back(b.GetSlot(s));
    f.wrote = b.GetLastRigWrite(scene.GetProgram().outputs[0].rigInput,
                                &f.write);
    f.overrides = scene.GetEvaluator().GetInteractiveOverrides();
    const rigExec::RigExecRigPose &pose = scene.GetPose();
    const auto domain = rigExec::RigExecFrameDomain::JointMatrix;
    for (size_t j = 0; j < pose.served.Count(domain); ++j)
        f.joints.push_back(pose.served.Matrix(domain, j));
    f.reach = Moved(pose, "/IkAsset/Rig/Signals.signal:handReach");
    return f;
}

bool
Same(const Frame &a, const Frame &b)
{
    if (a.tick != b.tick || a.state != b.state || a.slots != b.slots ||
        a.wrote != b.wrote || !(a.write == b.write) ||
        a.overrides != b.overrides || a.joints.size() != b.joints.size())
        return false;
    for (size_t j = 0; j < a.joints.size(); ++j)
        if (std::memcmp(a.joints[j].GetArray(), b.joints[j].GetArray(),
                        sizeof(double) * 16) != 0)
            return false;
    return std::memcmp(&a.reach, &b.reach, sizeof(double)) == 0;
}

/// The scripted session: the brain's target eases down, a drag holds the
/// control from tick 6 to 13 (moving twice), then blends back.
std::vector<Frame>
LiveSession(brainScene::SceneBrain &scene)
{
    std::vector<Frame> frames;
    std::string why;
    for (int t = 0; t < kTicks; ++t) {
        scene.GetBrain().PushInput(0, 0, brain::Value::Float(-0.1f * float(t)));
        if (t == 6)
            CHECK(scene.BeginDrag(kTx, VtValue(-2.0), &why));
        if (t == 9)
            CHECK(scene.UpdateDrag(kTx, VtValue(-2.2), &why));
        if (t == 9)
            CHECK(scene.UpdateDrag(kTx, VtValue(-2.4), &why));
        if (t == 13)
            CHECK(scene.EndDrag(kTx, &why));
        scene.Step();
        frames.push_back(Capture(scene));
    }
    return frames;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: brainSceneReplayTest <fixtures directory>\n");
        return 2;
    }
    const std::string fixtures = argv[1];
    const UsdStageRefPtr first = OpenFixture(fixtures, "ik_tap_brain.usda");
    std::unique_ptr<brainScene::SceneBrain> live =
        first ? MakeScene(first, "/IkAsset/Brain") : nullptr;
    CHECK(live);
    if (!live)
        return Finish("brainSceneReplay");
    const std::vector<Frame> recorded = LiveSession(*live);
    const std::vector<brain::InputEvent> history = live->GetBrain().GetRecording();
    size_t drags = 0, taps = 0;
    for (const brain::InputEvent &event : history) {
        drags += event.kind == brain::InputEvent::Kind::Drag;
        taps += event.kind == brain::InputEvent::Kind::Tap;
    }
    std::printf("  recorded %zu events (%zu drags, %zu taps) over %d ticks\n",
                history.size(), drags, taps, kTicks);
    // Drag samples are taken once per tick: begin, the move (one sample
    // for two mouse moves), release.
    CHECK(drags == 3);
    CHECK(taps >= size_t(kTicks - 1));
    // The drag's override stood and its blend ended within the session.
    bool sawOverride = false;
    for (const Frame &f : recorded)
        sawOverride = sawOverride || !f.overrides.empty();
    CHECK(sawOverride);
    CHECK(recorded.back().overrides.empty());

    // Replay on a fresh stage and evaluator.
    const UsdStageRefPtr second = OpenFixture(fixtures, "ik_tap_brain.usda");
    std::unique_ptr<brainScene::SceneBrain> replay =
        second ? MakeScene(second, "/IkAsset/Brain") : nullptr;
    CHECK(replay);
    if (!replay)
        return Finish("brainSceneReplay");
    for (int t = 0; t < kTicks; ++t) {
        replay->ReplayStep(history);
        const Frame f = Capture(*replay);
        if (!Same(f, recorded[size_t(t)]))
            std::printf("  replay differs at tick %d\n", t + 1);
        CHECK(Same(f, recorded[size_t(t)]));
    }
    // The replay's own recording is the history again.
    const std::vector<brain::InputEvent> &again =
        replay->GetBrain().GetRecording();
    CHECK(again.size() == history.size());

    // A second live session gives the same frames.
    const UsdStageRefPtr third = OpenFixture(fixtures, "ik_tap_brain.usda");
    std::unique_ptr<brainScene::SceneBrain> twin =
        third ? MakeScene(third, "/IkAsset/Brain") : nullptr;
    CHECK(twin);
    if (twin) {
        const std::vector<Frame> frames = LiveSession(*twin);
        for (size_t t = 0; t < frames.size(); ++t)
            CHECK(Same(frames[t], recorded[t]));
    }
    return Finish("brainSceneReplay");
}
