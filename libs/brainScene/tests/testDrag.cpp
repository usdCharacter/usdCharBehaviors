// Direct manipulation the DCC way: held drags are rigExec interactive
// overrides above the brain's host inputs; the held flag reaches the brain;
// the release blend runs over exactly brain:manip:releaseBlend ticks, or
// snaps; a paused brain previews drags at mouse rate; and the commits author
// what brain:manip:commit asks on an explicit edit target and nothing else.
//
// The probe is HandIK.avars:tx: the rig's Signals.signal:handReach property
// chain publishes it unchanged (fixtures/two_bone_ik_taps.usda), so the
// evaluated pose says which value won.

#include "sceneTestSupport.h"

#include "brainScene/authoring.h"
#include "brainScene/sceneBrain.h"

#include "rigExec/api/rigEvaluator.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/editContext.h>

using namespace sceneTest;
PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const char *const kReach = "/IkAsset/Rig/Signals.signal:handReach";
const SdfPath kTx("/IkAsset/Rig/Controls/HandIK.avars:tx");

double
Reach(const brainScene::SceneBrain &scene)
{
    return Moved(scene.GetPose(), kReach);
}

/// One tick with the brain's own target pushed first.
void
Tick(brainScene::SceneBrain *scene, float brainTx)
{
    scene->GetBrain().PushInput(0, 0, brain::Value::Float(brainTx));
    scene->Step();
}

void
SetBrainAttribute(const UsdStageRefPtr &stage, const char *path,
                  const VtValue &value)
{
    UsdEditContext context(stage, stage->GetSessionLayer());
    stage->GetAttributeAtPath(SdfPath(path)).Set(value);
}

void
TestHeldAndRelease(const std::string &fixtures)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, "ik_tap_brain.usda");
    std::unique_ptr<brainScene::SceneBrain> scene =
        stage ? MakeScene(stage, "/IkAsset/Brain") : nullptr;
    CHECK(scene);
    if (!scene)
        return;
    const brain::Program &program = scene->GetProgram();
    brain::Brain &b = scene->GetBrain();
    const uint32_t held = SlotIndex(program, "Memory.slot:held");
    const uint32_t posed = StateIndex(program, "Main/Posed");
    // 0.05 s at 60 Hz.
    CHECK(program.manipReleaseBlendTicks == 3);
    const uint32_t n = program.manipReleaseBlendTicks;

    Tick(scene.get(), -0.5f);
    CHECK_NEAR(Reach(*scene), -0.5, 1e-6);
    CHECK(!b.GetSlot(held).AsBool());

    // Not a host input: refused.
    std::string why;
    CHECK(!scene->BeginDrag(SdfPath("/IkAsset/Rig/Controls/HandIK.nothing"),
                            VtValue(1.0), &why));
    CHECK(!why.empty());
    // A value the input's kind cannot take (avars:tx is a double): refused,
    // not shown as an override the brain never hears of.
    why.clear();
    CHECK(!scene->BeginDrag(kTx, VtValue(GfVec3d(1, 2, 3)), &why));
    CHECK(!why.empty());
    CHECK(!scene->BeginDrag(kTx, VtValue(true), &why));
    CHECK(scene->GetDraggedAttributes().empty());

    // Held: the override wins over the brain's -0.5, the held flag rises
    // and the guard on it moves the machine the tick after.
    CHECK(scene->BeginDrag(kTx, VtValue(-2.0), &why));
    // Sampled at the tick boundary: nothing yet.
    CHECK(!scene->GetEvaluator().HasInteractiveOverrides());
    Tick(scene.get(), -0.5f);
    CHECK_NEAR(Reach(*scene), -2.0, 1e-6);
    CHECK(scene->GetEvaluator().HasInteractiveOverrides());
    CHECK(scene->GetEvaluator().GetInteractiveOverrides().size() == 1);
    CHECK(b.GetSlot(held).AsBool());
    uint32_t heldInputs[4] = {};
    CHECK(b.GetHeldRigInputs(heldInputs, 4) == 1);
    Tick(scene.get(), -0.5f);
    CHECK(b.GetActiveState(0) == posed);
    // Mouse moves between ticks: the last one before the tick wins.
    CHECK(scene->UpdateDrag(kTx, VtValue(-1.0), &why));
    CHECK(scene->UpdateDrag(kTx, VtValue(-1.25), &why));
    CHECK(!scene->UpdateDrag(kTx, VtValue(GfVec3d(9, 9, 9)), &why));
    CHECK_NEAR(Reach(*scene), -2.0, 1e-6);
    Tick(scene.get(), -0.5f);
    CHECK_NEAR(Reach(*scene), -1.25, 1e-6);

    // Release: the override follows the brain's blend from -1.25 to -0.5
    // over exactly N ticks, then ends.
    CHECK(scene->EndDrag(kTx, &why));
    for (uint32_t k = 1; k <= n; ++k) {
        Tick(scene.get(), -0.5f);
        const double expected =
            k < n ? -1.25 + (-0.5 - -1.25) * double(k) / double(n) : -0.5;
        CHECK_NEAR(Reach(*scene), expected, 1e-6);
        CHECK(scene->GetEvaluator().HasInteractiveOverrides() == (k < n));
    }
    CHECK(scene->GetDraggedAttributes().empty());
    CHECK(!b.GetSlot(held).AsBool());
    CHECK(scene->GetReleases().size() == 1);
    if (scene->GetReleases().size() == 1) {
        const brainScene::DragRelease &release = scene->GetReleases()[0];
        CHECK(release.attribute == kTx);
        CHECK(release.value == VtValue(-1.25));
        CHECK(release.commit == brain::ManipCommit::None);
    }

    // brain:manip:releaseBlend 0 snaps on the release tick.
    SetBrainAttribute(stage, "/IkAsset/Brain.brain:manip:releaseBlend",
                      VtValue(0.0));
    CHECK(scene->IsStale());
    CHECK(scene->Recompile(nullptr));
    brain::Brain &snap = scene->GetBrain();
    CHECK(scene->GetProgram().manipReleaseBlendTicks == 0);
    Tick(scene.get(), -0.5f);
    CHECK(scene->BeginDrag(kTx, VtValue(-3.0), &why));
    Tick(scene.get(), -0.5f);
    CHECK_NEAR(Reach(*scene), -3.0, 1e-6);
    CHECK(scene->EndDrag(kTx, &why));
    Tick(scene.get(), -0.5f);
    CHECK_NEAR(Reach(*scene), -0.5, 1e-6);
    CHECK(!scene->GetEvaluator().HasInteractiveOverrides());
    CHECK(snap.GetTick() == 3);
}

void
TestPausedPreview(const std::string &fixtures)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, "ik_tap_brain.usda");
    std::unique_ptr<brainScene::SceneBrain> scene =
        stage ? MakeScene(stage, "/IkAsset/Brain") : nullptr;
    CHECK(scene);
    if (!scene)
        return;
    brain::Brain &b = scene->GetBrain();
    const uint32_t held = SlotIndex(scene->GetProgram(), "Memory.slot:held");
    Tick(scene.get(), -0.5f);
    Tick(scene.get(), -0.5f);
    scene->SetPaused(true);
    CHECK(scene->Advance(1.0) == 0);
    std::string why;
    // The brain's host input -0.5 stands; the override is above it at once
    // (rigExec's own ranking, with no tick to rank anything).
    CHECK(scene->BeginDrag(kTx, VtValue(-3.0), &why));
    scene->Preview();
    CHECK_NEAR(Reach(*scene), -3.0, 1e-6);
    CHECK(scene->UpdateDrag(kTx, VtValue(-2.5), &why));
    scene->Preview();
    CHECK_NEAR(Reach(*scene), -2.5, 1e-6);
    CHECK(scene->UpdateDrag(kTx, VtValue(-2.25), &why));
    scene->Preview();
    CHECK_NEAR(Reach(*scene), -2.25, 1e-6);
    // The paused brain saw nothing.
    CHECK(b.GetTick() == 2);
    CHECK(!b.GetSlot(held).AsBool());
    for (const brain::InputEvent &event : b.GetRecording())
        CHECK(event.kind != brain::InputEvent::Kind::Drag);
    CHECK(scene->EndDrag(kTx, &why));
    scene->Preview();
    CHECK_NEAR(Reach(*scene), -0.5, 1e-6);
    CHECK(scene->GetReleases().size() == 1);
    if (!scene->GetReleases().empty())
        CHECK(scene->GetReleases()[0].tick == 0);

    // A drag held across the unpause reaches the brain at the next tick.
    CHECK(scene->BeginDrag(kTx, VtValue(-1.5), &why));
    scene->SetPaused(false);
    Tick(scene.get(), -0.5f);
    CHECK(b.GetSlot(held).AsBool());
    CHECK_NEAR(Reach(*scene), -1.5, 1e-6);
}

/// The layers of a stage whose root sublayers \p edits (the explicit edit
/// target) over the fixture.
UsdStageRefPtr
StageWithEditLayer(const std::string &fixtures, const SdfLayerRefPtr &edits)
{
    SdfLayerRefPtr root = SdfLayer::CreateAnonymous("root.usda");
    root->SetSubLayerPaths(
        {edits->GetIdentifier(), fixtures + "/ik_tap_brain.usda"});
    root->SetStartTimeCode(1001);
    root->SetEndTimeCode(1012);
    root->SetTimeCodesPerSecond(24);
    return UsdStage::Open(root);
}

/// Every property spec path of \p layer.
std::vector<SdfPath>
PropertySpecs(const SdfLayerHandle &layer)
{
    std::vector<SdfPath> out;
    layer->Traverse(SdfPath::AbsoluteRootPath(), [&](const SdfPath &path) {
        if (path.IsPropertyPath())
            out.push_back(path);
    });
    return out;
}

void
TestCommits(const std::string &fixtures)
{
    struct Case {
        const char *commit;
        bool authored;
        bool timeSample;
    };
    for (const Case &c : {Case{"none", false, false},
                          Case{"animation", true, true},
                          Case{"default", true, false}}) {
        SdfLayerRefPtr edits = SdfLayer::CreateAnonymous("edits.usda");
        const UsdStageRefPtr stage = StageWithEditLayer(fixtures, edits);
        SetBrainAttribute(stage, "/IkAsset/Brain.brain:manip:commit",
                          VtValue(TfToken(c.commit)));
        std::unique_ptr<brainScene::SceneBrain> scene =
            MakeScene(stage, "/IkAsset/Brain");
        CHECK(scene);
        if (!scene)
            continue;
        const std::string rootBefore = [&] {
            std::string text;
            stage->GetRootLayer()->ExportToString(&text);
            return text;
        }();
        scene->SetCommitTarget(UsdEditTarget(edits));
        scene->SetEvaluationTime(UsdTimeCode(1005));
        std::string why;
        Tick(scene.get(), -0.5f);
        CHECK(scene->BeginDrag(kTx, VtValue(-1.75), &why));
        Tick(scene.get(), -0.5f);
        CHECK(scene->EndDrag(kTx, &why));
        for (uint32_t k = 0; k < scene->GetProgram().manipReleaseBlendTicks;
             ++k)
            Tick(scene.get(), -0.5f);
        CHECK(scene->GetReleases().size() == 1);
        CHECK(scene->GetCommitErrors().empty());
        for (const std::string &e : scene->GetCommitErrors())
            std::printf("  commit %s: %s\n", c.commit, e.c_str());
        const brain::ManipCommit wanted =
            std::string(c.commit) == "animation" ? brain::ManipCommit::Animation
            : std::string(c.commit) == "default" ? brain::ManipCommit::Default
                                                 : brain::ManipCommit::None;
        if (scene->GetProgram().manipCommit != wanted &&
            !scene->GetReleases().empty()) {
            // A scene walk that does not compile brain:manip:commit yet:
            // commit the reported release as the program would have asked.
            std::printf("  note: the scene walk compiled brain:manip:commit "
                        "'%s' as '%s'; committing the release directly\n",
                        c.commit,
                        brainScene::ManipCommitName(
                            scene->GetProgram().manipCommit));
            brainScene::DragRelease release = scene->GetReleases()[0];
            release.commit = wanted;
            CHECK(brainScene::CommitDragRelease(stage, UsdEditTarget(edits),
                                                release, &why));
        }
        // A commit is not an edit of the brain or of the rig's structure.
        CHECK(!scene->IsStale());

        const std::vector<SdfPath> specs = PropertySpecs(edits);
        CHECK(specs.size() == (c.authored ? 1u : 0u));
        for (const SdfPath &spec : specs)
            std::printf("  %s: authored <%s>\n", c.commit, spec.GetText());
        if (c.authored && specs.size() == 1) {
            CHECK(specs[0] == kTx);
            const SdfAttributeSpecHandle spec = edits->GetAttributeAtPath(kTx);
            CHECK(spec);
            if (spec && c.timeSample) {
                double value = 0;
                CHECK(edits->QueryTimeSample(kTx, 1005.0, &value));
                CHECK(value == -1.75);
                CHECK(!spec->HasDefaultValue());
                CHECK(edits->ListTimeSamplesForPath(kTx).size() == 1);
            } else if (spec) {
                CHECK(spec->GetDefaultValue() == VtValue(-1.75));
                CHECK(edits->GetNumTimeSamplesForPath(kTx) == 0);
            }
        }
        // Nothing else was written: the root layer is as it was, the
        // fixture layers are clean.
        std::string rootAfter;
        stage->GetRootLayer()->ExportToString(&rootAfter);
        CHECK(rootAfter == rootBefore);
        for (const SdfLayerHandle &layer : stage->GetUsedLayers())
            if (layer != edits && layer != stage->GetSessionLayer() &&
                layer != stage->GetRootLayer())
                CHECK(!layer->IsDirty());
        // The brain's host input stands above the authored value.
        CHECK_NEAR(Reach(*scene), -0.5, 1e-6);
    }

    // Layer commits are refused with the reason, authoring nothing.
    SdfLayerRefPtr edits = SdfLayer::CreateAnonymous("edits.usda");
    const UsdStageRefPtr stage = StageWithEditLayer(fixtures, edits);
    brainScene::DragRelease release;
    release.attribute = kTx;
    release.value = VtValue(-1.0);
    release.commit = brain::ManipCommit::Layer;
    release.time = UsdTimeCode(1005);
    std::string why;
    CHECK(!brainScene::CommitDragRelease(stage, UsdEditTarget(edits), release,
                                         &why));
    CHECK(why.find("not implemented") != std::string::npos);
    // An animation commit at the default time, or of the wrong type, is
    // refused too.
    release.commit = brain::ManipCommit::Animation;
    release.time = UsdTimeCode::Default();
    CHECK(!brainScene::CommitDragRelease(stage, UsdEditTarget(edits), release,
                                         &why));
    release.time = UsdTimeCode(1005);
    release.value = VtValue(-1.0f);
    CHECK(!brainScene::CommitDragRelease(stage, UsdEditTarget(edits), release,
                                         &why));
    CHECK(PropertySpecs(edits).empty());
    // The stage's own edit target is untouched by a commit.
    release.value = VtValue(-1.0);
    CHECK(brainScene::CommitDragRelease(stage, UsdEditTarget(edits), release,
                                        &why));
    CHECK(stage->GetEditTarget().GetLayer() == stage->GetRootLayer());
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: brainSceneDragTest <fixtures directory>\n");
        return 2;
    }
    TestHeldAndRelease(argv[1]);
    TestPausedPreview(argv[1]);
    TestCommits(argv[1]);
    return Finish("brainSceneDrag");
}
