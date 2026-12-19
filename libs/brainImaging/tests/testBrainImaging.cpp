// A brain under Hydra: UsdImagingCreateSceneIndices over the IK tap brain
// (libs/brainScene/tests/fixtures/ik_tap_brain.usda) builds usdRig's rigExec
// chain, which applies brainImaging's input scene index upstream of itself.
// The brain ticks on SetTime, its write reaches the rig as rigExecInputs,
// the results index evaluates it in the same notice and answers the
// brain's tap request on the BrainRoot, and the next frame's tick reads the
// tap and changes state: the DCC's tap loop, through Hydra alone.
//
// Runs with PXR_PLUGINPATH_NAME naming rigExec's plugins (rigExecImaging
// among them), the usdBrain schema and this build's brainImaging plugin
// (tests/CMakeLists.txt); takes brainScene's fixtures directory.

#include "brainImaging/brainImaging.h"

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"

#include <pxr/base/tf/declarePtrs.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usdImaging/usdImaging/sceneIndices.h>
#include <pxr/usdImaging/usdImaging/stageSceneIndex.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++failures;                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (0)

const SdfPath kBrain("/IkAsset/Brain");
const SdfPath kHand("/IkAsset/Rig/Controls/HandIK");
const SdfPath kReach("/IkAsset/Rig/Signals.signal:handReach");
const TfToken kTx("avars:tx");

/// The brain input index inside the chain that ends at \p index.
brainImaging::BrainInputSceneIndex *
FindBrainIndex(const HdSceneIndexBaseRefPtr &index)
{
    std::vector<HdSceneIndexBaseRefPtr> stack{index};
    while (!stack.empty()) {
        HdSceneIndexBaseRefPtr scene = stack.back();
        stack.pop_back();
        if (auto *brain =
                dynamic_cast<brainImaging::BrainInputSceneIndex *>(get_pointer(scene)))
            return brain;
        if (auto *filtering =
                dynamic_cast<HdFilteringSceneIndexBase *>(get_pointer(scene)))
            for (const HdSceneIndexBaseRefPtr &input : filtering->GetInputScenes())
                stack.push_back(input);
    }
    return nullptr;
}

/// Counts dirties of one locator per prim.
class Counter final : public HdSceneIndexObserver {
public:
    explicit Counter(const TfToken &name) : _locator(name) {}
    void PrimsAdded(const HdSceneIndexBase &, const AddedPrimEntries &) override {}
    void PrimsRemoved(const HdSceneIndexBase &, const RemovedPrimEntries &) override {}
    void PrimsRenamed(const HdSceneIndexBase &, const RenamedPrimEntries &) override {}
    void PrimsDirtied(const HdSceneIndexBase &,
                      const DirtiedPrimEntries &entries) override
    {
        for (const DirtiedPrimEntry &entry : entries)
            if (entry.dirtyLocators.Intersects(_locator))
                ++counts[entry.primPath];
    }
    std::map<SdfPath, int> counts;

private:
    HdDataSourceLocator _locator;
};

HdContainerDataSourceHandle
Child(const HdSceneIndexBaseRefPtr &index, const SdfPath &path,
      const TfToken &name)
{
    const HdSceneIndexPrim prim = index->GetPrim(path);
    return prim.dataSource ? HdContainerDataSource::Cast(prim.dataSource->Get(name))
                           : HdContainerDataSourceHandle();
}

uint32_t
StateIndex(const brain::Program &program, const std::string &label)
{
    for (uint32_t i = 0; i < program.states.size(); ++i)
        if (program.states[i].label == label)
            return i;
    return brain::kNone;
}

void
TestStageDirectory()
{
    const UsdStageRefPtr a = UsdStage::CreateInMemory();
    const UsdStageRefPtr b = UsdStage::CreateInMemory();
    const uint64_t ka = brainImaging::KeyForStage(a);
    const uint64_t kb = brainImaging::KeyForStage(b);
    CHECK(ka != 0 && kb != 0 && ka != kb);
    CHECK(brainImaging::KeyForStage(a) == ka);
    CHECK(brainImaging::FindStage(ka) == a);
    CHECK(brainImaging::FindStage(kb) == b);
    CHECK(!brainImaging::FindStage(0));
    CHECK(!brainImaging::FindStage(kb + 1000));
}

void
TestTapLoop(const std::string &fixtures)
{
    const UsdStageRefPtr stage =
        UsdStage::Open(fixtures + "/ik_tap_brain.usda");
    CHECK(stage);
    if (!stage)
        return;
    UsdImagingCreateSceneIndicesInfo info;
    info.stage = stage;
    const UsdImagingSceneIndices indices = UsdImagingCreateSceneIndices(info);
    const HdSceneIndexBaseRefPtr &final = indices.finalSceneIndex;

    brainImaging::BrainInputSceneIndex *index = FindBrainIndex(final);
    CHECK(index);
    if (!index)
        return;
    for (const std::string &error : index->GetErrors())
        std::printf("  %s\n", error.c_str());
    CHECK(index->GetErrors().empty());
    CHECK(index->GetBrainRoots() == std::vector<SdfPath>{kBrain});
    brainScene::SceneBrain *scene = index->GetSceneBrain(kBrain);
    CHECK(scene);
    if (!scene)
        return;

    // The tap request is on the BrainRoot from the start.
    const HdContainerDataSourceHandle requests =
        Child(final, kBrain, brainImaging::RigExecTapRequestsToken());
    CHECK(requests);
    if (requests) {
        const auto paths = HdTypedSampledDataSource<VtArray<SdfPath>>::Cast(
            requests->Get(brainImaging::RigExecTapPathsToken()));
        CHECK(paths && paths->GetTypedValue(0) == VtArray<SdfPath>{kReach});
    }

    Counter inputs(brainImaging::RigExecInputsToken());
    Counter taps(brainImaging::RigExecTapsToken());
    final->AddObserver(HdSceneIndexObserverPtr(&inputs));
    final->AddObserver(HdSceneIndexObserverPtr(&taps));

    const brain::Program &program = scene->GetProgram();
    const uint32_t idle = StateIndex(program, "Main/Idle");
    const uint32_t reached = StateIndex(program, "Main/Reached");
    brain::Brain &b = scene->GetBrain();
    CHECK(b.GetActiveState(0) == idle);

    // A push holds for one tick, and the brain ticks at 60 Hz on a 24
    // time codes a second stage: a tick is 0.4 time codes. Each SetTime
    // below crosses exactly one tick boundary, as a host pushing every tick
    // would (testLive's Step).
    //
    // Tick 1: the brain writes tx = -2; the rig sees it at this time.
    const double start = stage->GetStartTimeCode();
    CHECK(b.PushInput(0, 0, brain::Value::Float(-2)));
    indices.stageSceneIndex->SetTime(UsdTimeCode(start + 0.5));
    CHECK(b.GetTick() == 1);
    CHECK(inputs.counts[kHand] == 1);
    const HdContainerDataSourceHandle written =
        Child(final, kHand, brainImaging::RigExecInputsToken());
    CHECK(written);
    if (written) {
        const auto tx = HdSampledDataSource::Cast(written->Get(kTx));
        CHECK(tx);
        if (tx) {
            const VtValue v = tx->GetValue(0);
            CHECK(v.IsHolding<double>() || v.IsHolding<float>());
            const double d = v.IsHolding<double>() ? v.UncheckedGet<double>()
                             : v.IsHolding<float>() ? double(v.UncheckedGet<float>())
                                                    : 0.0;
            CHECK(std::fabs(d + 2.0) < 1e-6);
        }
    }
    // The results index evaluated it and owes the brain its tap.
    CHECK(taps.counts[kBrain] >= 1);
    std::map<SdfPath, VtValue> values;
    uint64_t generation = 0;
    CHECK(brainImaging::ReadTaps(
        Child(final, kBrain, brainImaging::RigExecTapsToken()), &values,
        &generation));
    CHECK(values.count(kReach) == 1);
    if (values.count(kReach)) {
        const VtValue &v = values[kReach];
        CHECK(v.IsHolding<float>() &&
              std::fabs(v.UncheckedGet<float>() + 2.0f) < 1e-6f);
        if (!v.IsHolding<float>())
            std::printf("  handReach holds %s\n", v.GetTypeName().c_str());
    }
    // Not fed yet: taps are one frame late.
    CHECK(b.GetActiveState(0) == idle);
    CHECK(index->GetTapDirtyCount() >= 1);

    // Tick 2: the tick reads the tap and the machine moves.
    const uint64_t reads = index->GetTapReadCount();
    CHECK(b.PushInput(0, 0, brain::Value::Float(-2)));
    indices.stageSceneIndex->SetTime(UsdTimeCode(start + 0.9));
    CHECK(index->GetTapReadCount() == reads + 1);
    CHECK(b.GetActiveState(0) == reached);
    // An unchanged write is not dirtied again.
    CHECK(inputs.counts[kHand] == 1);

    final->RemoveObserver(HdSceneIndexObserverPtr(&inputs));
    final->RemoveObserver(HdSceneIndexObserverPtr(&taps));
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: %s <brainScene fixtures directory>\n", argv[0]);
        return 2;
    }
    TestStageDirectory();
    TestTapLoop(argv[1]);
    if (failures)
        std::printf("testBrainImaging: %d check(s) FAILED\n", failures);
    else
        std::printf("testBrainImaging: ok\n");
    return failures ? 1 : 0;
}
