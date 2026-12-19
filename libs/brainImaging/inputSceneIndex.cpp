// BrainInputSceneIndex: the brains of a stage, ticked from Hydra time and
// evaluated by rigExec's imaging chain (brainImaging.h).
//
// One frame, for one BrainRoot:
//  1. SetTime dirties brain/time on the BrainRoot (the adapter's trigger);
//  2. _PrimsDirtied, before forwarding: when the chain's results index
//     dirtied rigExecTaps on the BrainRoot since the last tick, the taps are
//     read now (GetPrim on the chain output) and staged; the SceneBrain
//     advances to the new time (SceneBrainOptions::evaluateRig is false, so
//     no evaluation of its own) and its committed host inputs become
//     rigExecInputs on the prims they belong to;
//  3. the batch is forwarded with a rigExecInputs dirty appended for every
//     prim whose inputs changed, so the results index pulls them in the
//     same notice that carries rigExec/time and evaluates them;
//  4. that generation dirties rigExecTaps on the BrainRoot; the observer
//     only notes it (no reading or dirtying inside another index's
//     notice), and step 2 of the next frame reads it: one frame late, as
//     a DCC tap is one tick late.

#include "brainImaging/brainImaging.h"

#include "brainLoader/loader.h"

#include "rigExec/api/rigEvaluator.h"
#include "rigExec/internal/valueAddress.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/dataSourceTypeDefs.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/usd/usd/timeCode.h>

#include <algorithm>
#include <memory>
#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainImaging {

// clang-format off
TF_DEFINE_PRIVATE_TOKENS(
    _tokens,
    (brain)
    (stageKey)
    (time)
    (rigExecInputs)
    (rigExecTapRequests)
    (rigExecTaps)
    (paths)
    (values)
    (generation)
    (rigExecChainOutput));
// clang-format on

const TfToken &BrainContainerToken() { return _tokens->brain; }
const TfToken &BrainStageKeyToken() { return _tokens->stageKey; }
const TfToken &BrainTimeToken() { return _tokens->time; }
const TfToken &RigExecInputsToken() { return _tokens->rigExecInputs; }
const TfToken &RigExecTapRequestsToken() { return _tokens->rigExecTapRequests; }
const TfToken &RigExecTapsToken() { return _tokens->rigExecTaps; }
const TfToken &RigExecTapPathsToken() { return _tokens->paths; }
const TfToken &RigExecTapValuesToken() { return _tokens->values; }
const TfToken &RigExecTapGenerationToken() { return _tokens->generation; }
const TfToken &RigExecChainOutputToken() { return _tokens->rigExecChainOutput; }

namespace {

const HdDataSourceLocator &
_TimeLocator()
{
    static const HdDataSourceLocator locator(_tokens->brain, _tokens->time);
    return locator;
}

const HdDataSourceLocator &
_InputsLocator()
{
    static const HdDataSourceLocator locator(_tokens->rigExecInputs);
    return locator;
}

const HdDataSourceLocator &
_RequestsLocator()
{
    static const HdDataSourceLocator locator(_tokens->rigExecTapRequests);
    return locator;
}

const HdDataSourceLocator &
_TapsLocator()
{
    static const HdDataSourceLocator locator(_tokens->rigExecTaps);
    return locator;
}

/// The SdfPath array of \p container's `paths` child.
bool
_ReadPaths(const HdContainerDataSourceHandle &container,
           VtArray<SdfPath> *paths)
{
    const HdPathArrayDataSourceHandle source =
        HdPathArrayDataSource::Cast(container->Get(_tokens->paths));
    if (!source)
        return false;
    *paths = source->GetTypedValue(0.0f);
    return true;
}

} // namespace

bool
ReadTaps(const HdContainerDataSourceHandle &taps,
         std::map<SdfPath, VtValue> *values, uint64_t *generation)
{
    if (!taps)
        return false;
    VtArray<SdfPath> paths;
    const HdVectorDataSourceHandle vector =
        HdVectorDataSource::Cast(taps->Get(_tokens->values));
    if (!_ReadPaths(taps, &paths) || !vector)
        return false;
    values->clear();
    const size_t count = std::min(paths.size(), vector->GetNumElements());
    for (size_t i = 0; i < count; ++i) {
        const HdSampledDataSourceHandle value =
            HdSampledDataSource::Cast(vector->GetElement(i));
        (*values)[paths[i]] = value ? value->GetValue(0.0f) : VtValue();
    }
    if (generation) {
        const auto source =
            HdTypedSampledDataSource<uint64_t>::Cast(taps->Get(_tokens->generation));
        *generation = source ? source->GetTypedValue(0.0f) : 0;
    }
    return true;
}

// --- the observer on the chain's output ------------------------------------------

class BrainInputSceneIndex::_TapObserver final : public HdSceneIndexObserver {
public:
    explicit _TapObserver(BrainInputSceneIndex *owner) : _owner(owner) {}

    void PrimsAdded(const HdSceneIndexBase &, const AddedPrimEntries &) override {}
    void PrimsRemoved(const HdSceneIndexBase &,
                      const RemovedPrimEntries &) override
    {
    }
    void PrimsRenamed(const HdSceneIndexBase &,
                      const RenamedPrimEntries &) override
    {
    }
    void PrimsDirtied(const HdSceneIndexBase &,
                      const DirtiedPrimEntries &entries) override
    {
        // Notes only: the read waits for the brain's next tick.
        for (const DirtiedPrimEntry &entry : entries)
            if (entry.dirtyLocators.Intersects(_TapsLocator()))
                _owner->_OnTapsDirtied(entry.primPath);
    }

private:
    BrainInputSceneIndex *_owner;
};

// --- the scene index ------------------------------------------------------------

BrainInputSceneIndexRefPtr
BrainInputSceneIndex::New(const HdSceneIndexBaseRefPtr &input,
                          const HdContainerDataSourceHandle &inputArgs)
{
    auto candidate =
        std::make_unique<BrainInputSceneIndex>(_FactoryTag(0), input, inputArgs);
    return TfCreateRefPtr(candidate.release());
}

BrainInputSceneIndex::BrainInputSceneIndex(
    _FactoryTag, const HdSceneIndexBaseRefPtr &input,
    const HdContainerDataSourceHandle &inputArgs)
    : HdSingleInputFilteringSceneIndexBase(input), _inputArgs(inputArgs),
      _observer(std::make_unique<_TapObserver>(this)),
      _published(std::make_shared<_Published>())
{
    SetDisplayName("Brain inputs");
    // BrainRoots already in the input (a chain built over a populated
    // index) start now; the rest start on their PrimsAdded.
    std::vector<SdfPath> stack{SdfPath::AbsoluteRootPath()};
    while (!stack.empty()) {
        const SdfPath path = stack.back();
        stack.pop_back();
        const HdSceneIndexPrim prim = input->GetPrim(path);
        if (prim.primType.IsEmpty())
            _NoteBrainRoot(path, prim.dataSource);
        for (const SdfPath &child : input->GetChildPrimPaths(path))
            stack.push_back(child);
    }
    HdSceneIndexObserver::DirtiedPrimEntries ignored;
    _Publish(&ignored);
}

BrainInputSceneIndex::~BrainInputSceneIndex()
{
    if (_observed)
        _observed->RemoveObserver(HdSceneIndexObserverPtr(_observer.get()));
}

HdSceneIndexPrim
BrainInputSceneIndex::GetPrim(const SdfPath &primPath) const
{
    HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(primPath);
    std::shared_ptr<const _Published> published;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        published = _published;
    }
    TfToken names[2];
    HdDataSourceBaseHandle values[2];
    size_t count = 0;
    const auto requests = published->requests.find(primPath);
    if (requests != published->requests.end()) {
        names[count] = _tokens->rigExecTapRequests;
        values[count++] = requests->second;
    }
    const auto inputs = published->inputs.find(primPath);
    if (inputs != published->inputs.end()) {
        names[count] = _tokens->rigExecInputs;
        values[count++] = inputs->second;
    }
    if (count == 0)
        return prim;
    // Ours first: an input from further upstream on the same attribute
    // loses to the brain's write (rigExec takes one value per attribute).
    prim.dataSource = HdOverlayContainerDataSource::OverlayedContainerDataSources(
        HdRetainedContainerDataSource::New(count, names, values),
        prim.dataSource);
    return prim;
}

SdfPathVector
BrainInputSceneIndex::GetChildPrimPaths(const SdfPath &primPath) const
{
    return _GetInputSceneIndex()->GetChildPrimPaths(primPath);
}

std::vector<SdfPath>
BrainInputSceneIndex::GetBrainRoots() const
{
    std::vector<SdfPath> roots;
    for (const auto &[path, brain] : _brains)
        roots.push_back(path);
    return roots;
}

brainScene::SceneBrain *
BrainInputSceneIndex::GetSceneBrain(const SdfPath &root)
{
    const auto found = _brains.find(root);
    return found == _brains.end() ? nullptr : found->second.scene.get();
}

std::vector<std::string>
BrainInputSceneIndex::GetErrors() const
{
    std::vector<std::string> errors;
    for (const auto &[path, error] : _errors)
        errors.push_back("<" + path.GetString() + ">: " + error);
    return errors;
}

uint64_t
BrainInputSceneIndex::GetTapDirtyCount() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _tapDirties;
}

uint64_t
BrainInputSceneIndex::GetTapReadCount() const
{
    return _tapReads;
}

void
BrainInputSceneIndex::_NoteBrainRoot(const SdfPath &path,
                                     const HdContainerDataSourceHandle &data)
{
    if (!data || _brains.count(path) || _errors.count(path))
        return;
    const HdContainerDataSourceHandle brainData =
        HdContainerDataSource::Cast(data->Get(_tokens->brain));
    if (!brainData)
        return;
    const auto key = HdTypedSampledDataSource<uint64_t>::Cast(
        brainData->Get(_tokens->stageKey));
    const UsdStageRefPtr stage = key ? FindStage(key->GetTypedValue(0.0f))
                                     : UsdStageRefPtr();
    if (!stage) {
        _errors[path] = "its stage is not in brainImaging's stage directory";
        return;
    }
    brainScene::SceneBrainOptions options;
    options.evaluateRig = false;
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    std::unique_ptr<brainScene::SceneBrain> scene =
        brainScene::SceneBrain::Create(stage, path, options, &diagnostics);
    if (!scene) {
        std::string why;
        for (const brainLoader::LoadDiagnostic &d : diagnostics)
            why += (why.empty() ? "" : "; ") + brainLoader::FormatDiagnostic(d);
        _errors[path] = why.empty() ? "the brain did not compile" : why;
        TF_WARN("brainImaging: the brain at <%s> does not run: %s",
                path.GetText(), _errors[path].c_str());
        return;
    }
    if (const size_t unpublished = scene->GetUnpublishedTapCount())
        TF_WARN("brainImaging: %zu tap(s) of the brain at <%s> read solver "
                "frames or op outputs, which rigExec's imaging chain does not "
                "publish; they are never fed under Hydra",
                unpublished, path.GetText());
    _Brain &brain = _brains[path];
    brain.scene = std::move(scene);
}

HdSceneIndexBasePtr
BrainInputSceneIndex::_ChainOutput()
{
    if (_observed || !_inputArgs)
        return _observed;
    const HdSampledDataSourceHandle source =
        HdSampledDataSource::Cast(_inputArgs->Get(_tokens->rigExecChainOutput));
    if (!source)
        return _observed;
    const VtValue value = source->GetValue(0.0f);
    if (!value.IsHolding<HdSceneIndexBasePtr>())
        return _observed;
    const HdSceneIndexBasePtr output = value.UncheckedGet<HdSceneIndexBasePtr>();
    if (!output)
        return _observed;
    _observed = output;
    _observed->AddObserver(HdSceneIndexObserverPtr(_observer.get()));
    // Generations published before the observer was in place: read once.
    for (auto &[root, brain] : _brains)
        brain.tapsPending = true;
    return _observed;
}

void
BrainInputSceneIndex::_OnTapsDirtied(const SdfPath &root)
{
    const auto found = _brains.find(root);
    if (found == _brains.end())
        return;
    found->second.tapsPending = true;
    std::lock_guard<std::mutex> lock(_mutex);
    ++_tapDirties;
}

void
BrainInputSceneIndex::_ReadTaps(const SdfPath &root, _Brain *brain)
{
    const HdSceneIndexBasePtr output = _ChainOutput();
    if (!brain->tapsPending || brain->requests.empty() || !output)
        return;
    brain->tapsPending = false;
    const HdSceneIndexPrim prim = output->GetPrim(root);
    if (!prim.dataSource)
        return;
    std::map<SdfPath, VtValue> values;
    if (!ReadTaps(HdContainerDataSource::Cast(prim.dataSource->Get(
                      _tokens->rigExecTaps)),
                  &values, nullptr))
        return;
    brain->scene->StagePublishedTaps(values);
    ++_tapReads;
}

void
BrainInputSceneIndex::_Tick(const SdfPath &root, _Brain *brain)
{
    const HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(root);
    const HdSampledDataSourceHandle time =
        prim.dataSource
            ? HdSampledDataSource::Cast(
                  HdContainerDataSource::Get(prim.dataSource, _TimeLocator()))
            : HdSampledDataSourceHandle();
    if (!time)
        return;
    const VtValue value = time->GetValue(0.0f);
    if (!value.IsHolding<UsdTimeCode>())
        return;
    _ReadTaps(root, brain);
    brain->scene->AdvanceTo(value.UncheckedGet<UsdTimeCode>());
}

void
BrainInputSceneIndex::_Publish(HdSceneIndexObserver::DirtiedPrimEntries *dirtied)
{
    auto next = std::make_shared<_Published>();
    for (auto &[root, brain] : _brains) {
        // What the brain's taps read, on the BrainRoot.
        VtArray<SdfPath> requests;
        for (const SdfPath &source : brain.scene->GetPublishedTapSources())
            requests.push_back(source);
        if (requests != brain.requests)
            dirtied->emplace_back(root, HdDataSourceLocatorSet{_RequestsLocator()});
        brain.requests = requests;
        if (!requests.empty())
            next->requests[root] = HdRetainedContainerDataSource::New(
                _tokens->paths,
                HdRetainedTypedSampledDataSource<VtArray<SdfPath>>::New(requests));

        // What the brain wrote and committed this tick, by owning prim.
        for (const rigExec::RigExecValueOverride &input :
             brain.scene->GetEvaluator().GetUpstreamInputs()) {
            if (input.attribute.IsEmpty() || input.value.IsEmpty())
                continue;
            next->values[input.prim][input.attribute] = input.value;
        }
    }

    std::shared_ptr<const _Published> previous;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        previous = _published;
    }
    for (const auto &[prim, attributes] : next->values) {
        std::vector<TfToken> names;
        std::vector<HdDataSourceBaseHandle> sources;
        for (const auto &[attribute, value] : attributes) {
            names.push_back(attribute);
            sources.push_back(HdRetainedSampledDataSource::New(value));
        }
        next->inputs[prim] = HdRetainedContainerDataSource::New(
            names.size(), names.data(), sources.data());
        const auto before = previous->values.find(prim);
        if (before == previous->values.end() || before->second != attributes)
            dirtied->emplace_back(prim, HdDataSourceLocatorSet{_InputsLocator()});
    }
    for (const auto &[prim, attributes] : previous->values)
        if (!next->values.count(prim))
            dirtied->emplace_back(prim, HdDataSourceLocatorSet{_InputsLocator()});
    std::lock_guard<std::mutex> lock(_mutex);
    _published = std::move(next);
}

void
BrainInputSceneIndex::_PrimsAdded(
    const HdSceneIndexBase &,
    const HdSceneIndexObserver::AddedPrimEntries &entries)
{
    const size_t before = _brains.size();
    for (const auto &entry : entries) {
        // A BrainRoot has no prim adapter, so no Hydra type.
        if (entry.primType.IsEmpty())
            _NoteBrainRoot(entry.primPath,
                           _GetInputSceneIndex()->GetPrim(entry.primPath).dataSource);
    }
    if (_brains.size() == before) {
        _SendPrimsAdded(entries);
        return;
    }
    // The new BrainRoots' requests are in their added data; a prim that
    // already carries published inputs keeps them.
    HdSceneIndexObserver::DirtiedPrimEntries dirtied;
    _Publish(&dirtied);
    _SendPrimsAdded(entries);
    if (!dirtied.empty())
        _SendPrimsDirtied(dirtied);
}

void
BrainInputSceneIndex::_PrimsRemoved(
    const HdSceneIndexBase &,
    const HdSceneIndexObserver::RemovedPrimEntries &entries)
{
    bool dropped = false;
    for (const auto &entry : entries) {
        for (auto it = _brains.begin(); it != _brains.end();) {
            if (it->first.HasPrefix(entry.primPath)) {
                it = _brains.erase(it);
                dropped = true;
            } else {
                ++it;
            }
        }
        for (auto it = _errors.begin(); it != _errors.end();)
            it = it->first.HasPrefix(entry.primPath) ? _errors.erase(it)
                                                     : std::next(it);
    }
    _SendPrimsRemoved(entries);
    if (!dropped)
        return;
    // The inputs a dropped brain wrote stand no more.
    HdSceneIndexObserver::DirtiedPrimEntries dirtied;
    _Publish(&dirtied);
    if (!dirtied.empty())
        _SendPrimsDirtied(dirtied);
}

void
BrainInputSceneIndex::_PrimsDirtied(
    const HdSceneIndexBase &,
    const HdSceneIndexObserver::DirtiedPrimEntries &entries)
{
    bool ticked = false;
    if (!_brains.empty()) {
        for (const auto &entry : entries) {
            if (!entry.dirtyLocators.Intersects(_TimeLocator()))
                continue;
            const auto found = _brains.find(entry.primPath);
            if (found == _brains.end())
                continue;
            _Tick(found->first, &found->second);
            ticked = true;
        }
    }
    if (!ticked) {
        _SendPrimsDirtied(entries);
        return;
    }
    // The ticks' inputs travel in the same notice as the time that made
    // them, so the results index evaluates them for this frame.
    HdSceneIndexObserver::DirtiedPrimEntries forwarded(entries);
    _Publish(&forwarded);
    _SendPrimsDirtied(forwarded);
}

} // namespace brainImaging
