#ifndef BRAIN_IMAGING_BRAIN_IMAGING_H
#define BRAIN_IMAGING_BRAIN_IMAGING_H

/// brainImaging: brains under Hydra 2.0. The brain runs as a scene index
/// upstream of usdRig's rigExec imaging chain, the rig is evaluated by that
/// chain, and the brain reads the rig's results back through Hydra. Nothing
/// here links rigExec's imaging library: the two meet only on the Hydra
/// names usdRig documents (docs/specs/upstream-inputs.md in usdRig).
///
/// ```text
/// UsdImagingStageSceneIndex   (brain/time, brain/stageKey on BrainRoots)
///   -> BrainInputSceneIndex   ticks each BrainRoot's SceneBrain on its
///                             brain/time dirty; publishes rigExecInputs on
///                             the prims its writes land on and
///                             rigExecTapRequests on the BrainRoot
///   -> rigExec chain          (pruning ... results ... onion skin)
///        results index answers rigExecTaps on the BrainRoot and dirties
///        it after each generation
///   BrainInputSceneIndex's observer on the chain output queues that
///   dirty; the next tick reads rigExecTaps and feeds the brain.
/// ```
///
/// The input scene index is an HdSceneIndexPlugin
/// (BrainImagingInputSceneIndexPlugin) that rigExec applies to its own
/// input, ordered by the "rigExecUpstream" entry of this library's
/// plugInfo; the BrainRoot data comes from a keyless UsdImaging API schema
/// adapter (BrainImagingAdapter). docs/dcc.md, "Under Hydra", is the guide.
///
/// Owner thread of the stage only, like brainScene: the brains tick inside
/// the PrimsDirtied that UsdImagingStageSceneIndex::SetTime sends.

#include "brainScene/sceneBrain.h"

#include <pxr/base/tf/refPtr.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace brainImaging {

/// The `brain` container the adapter contributes to BrainRoot prims, and
/// its leaves: `stageKey`, a uint64_t naming the prim's stage in this
/// library's stage directory (FindStage), and `time`, a time-varying
/// UsdTimeCode the stage scene index dirties on every SetTime.
const pxr::TfToken &BrainContainerToken();
const pxr::TfToken &BrainStageKeyToken();
const pxr::TfToken &BrainTimeToken();

/// The Hydra names of usdRig's rigExec imaging chain (sceneIndices.h there).
const pxr::TfToken &RigExecInputsToken();      // "rigExecInputs"
const pxr::TfToken &RigExecTapRequestsToken(); // "rigExecTapRequests"
const pxr::TfToken &RigExecTapsToken();        // "rigExecTaps"
const pxr::TfToken &RigExecTapPathsToken();    // "paths"
const pxr::TfToken &RigExecTapValuesToken();   // "values"
const pxr::TfToken &RigExecTapGenerationToken(); // "generation"
const pxr::TfToken &RigExecChainOutputToken(); // "rigExecChainOutput"

/// The stage directory: the adapter keys each stage it images, and the
/// scene index, built with no stage, finds it again. A key is never
/// reused; a stage that expired finds nothing.
uint64_t KeyForStage(const pxr::UsdStagePtr &stage);
pxr::UsdStageRefPtr FindStage(uint64_t key);

/// The taps one rigExecTaps container answers: values keyed by requested
/// path (an empty VtValue where the generation holds nothing), and the
/// generation they were read from. False when \p taps is not a
/// rigExecTaps container.
bool ReadTaps(const pxr::HdContainerDataSourceHandle &taps,
              std::map<pxr::SdfPath, pxr::VtValue> *values,
              uint64_t *generation);

class BrainInputSceneIndex;
using BrainInputSceneIndexRefPtr = pxr::TfRefPtr<BrainInputSceneIndex>;

/// The scene index that runs the brains. See the header comment.
class BrainInputSceneIndex : public pxr::HdSingleInputFilteringSceneIndexBase {
public:
    /// \p inputArgs may carry rigExecChainOutput (an HdSampledDataSource
    /// whose value is the chain's output HdSceneIndexBasePtr once built);
    /// without it, taps are not read back.
    static BrainInputSceneIndexRefPtr
    New(const pxr::HdSceneIndexBaseRefPtr &input,
        const pxr::HdContainerDataSourceHandle &inputArgs);
    ~BrainInputSceneIndex() override;

    pxr::HdSceneIndexPrim GetPrim(const pxr::SdfPath &primPath) const override;
    pxr::SdfPathVector GetChildPrimPaths(
        const pxr::SdfPath &primPath) const override;

    // --- for hosts and tests ---------------------------------------------------

    /// The BrainRoots running, in path order.
    std::vector<pxr::SdfPath> GetBrainRoots() const;
    /// The SceneBrain of the BrainRoot at \p root; null when none runs
    /// there (none was found, or it did not compile: GetErrors).
    brainScene::SceneBrain *GetSceneBrain(const pxr::SdfPath &root);
    /// Why each BrainRoot that does not run does not, one line each.
    std::vector<std::string> GetErrors() const;
    /// How many rigExecTaps dirties the observer queued, and how many tap
    /// reads fed a brain.
    uint64_t GetTapDirtyCount() const;
    uint64_t GetTapReadCount() const;

private:
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// For New, through std::make_unique.
    BrainInputSceneIndex(_FactoryTag, const pxr::HdSceneIndexBaseRefPtr &input,
                         const pxr::HdContainerDataSourceHandle &inputArgs);

protected:

    void _PrimsAdded(
        const pxr::HdSceneIndexBase &sender,
        const pxr::HdSceneIndexObserver::AddedPrimEntries &entries) override;
    void _PrimsRemoved(
        const pxr::HdSceneIndexBase &sender,
        const pxr::HdSceneIndexObserver::RemovedPrimEntries &entries) override;
    void _PrimsDirtied(
        const pxr::HdSceneIndexBase &sender,
        const pxr::HdSceneIndexObserver::DirtiedPrimEntries &entries) override;

private:
    class _TapObserver;
    struct _Brain {
        std::unique_ptr<brainScene::SceneBrain> scene;
        /// What rigExecTapRequests names.
        pxr::VtArray<pxr::SdfPath> requests;
        /// The observer saw rigExecTaps dirtied since the last read.
        bool tapsPending = false;
    };
    /// What GetPrim overlays, swapped whole under _mutex.
    struct _Published {
        /// rigExecTapRequests per BrainRoot.
        std::map<pxr::SdfPath, pxr::HdContainerDataSourceHandle> requests;
        /// rigExecInputs per prim a brain writes to.
        std::map<pxr::SdfPath, pxr::HdContainerDataSourceHandle> inputs;
        /// The values behind `inputs`, per prim and attribute, to tell what
        /// changed.
        std::map<pxr::SdfPath, std::map<pxr::TfToken, pxr::VtValue>> values;
    };

    void _NoteBrainRoot(const pxr::SdfPath &path,
                        const pxr::HdContainerDataSourceHandle &data);
    void _Tick(const pxr::SdfPath &root, _Brain *brain);
    void _ReadTaps(const pxr::SdfPath &root, _Brain *brain);
    pxr::HdSceneIndexBasePtr _ChainOutput();
    /// Rebuilds what is published from every brain's committed inputs;
    /// appends a dirty for each prim whose rigExecInputs or
    /// rigExecTapRequests changed.
    void _Publish(pxr::HdSceneIndexObserver::DirtiedPrimEntries *dirtied);
    void _OnTapsDirtied(const pxr::SdfPath &root);

    pxr::HdContainerDataSourceHandle _inputArgs;
    std::map<pxr::SdfPath, _Brain> _brains;
    std::map<pxr::SdfPath, std::string> _errors;
    std::unique_ptr<_TapObserver> _observer;
    pxr::HdSceneIndexBasePtr _observed;

    mutable std::mutex _mutex;
    std::shared_ptr<const _Published> _published;
    uint64_t _tapDirties = 0;
    uint64_t _tapReads = 0;
};

} // namespace brainImaging

#endif
