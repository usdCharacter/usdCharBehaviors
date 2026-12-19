// The BrainRoot's data under UsdImaging: a keyless API schema adapter, like
// usdRig's rig time trigger (rigAdapter.cpp there), so its container is
// overlaid onto whatever data the prim already gets instead of replacing
// it. It contributes `brain/stageKey` (which stage the BrainRoot is on: the
// input scene index is built with no stage) and `brain/time`, a leaf
// flagged time-varying so every UsdImagingStageSceneIndex::SetTime dirties
// it: the input scene index ticks the brain on that dirty. Every other
// prim pays one type-name comparison and gets nothing.

#include "brainImaging/brainImaging.h"

#include "brainLoader/schemaTokens.h"

#include <pxr/base/tf/registryManager.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/dataSourceLocator.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/timeCode.h>
#include <pxr/usdImaging/usdImaging/apiSchemaAdapter.h>
#include <pxr/usdImaging/usdImaging/dataSourceStageGlobals.h>

#include <iterator>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

/// brain/time: the stage scene index's current time, read live. A plain
/// HdSampledDataSource holding a UsdTimeCode, so the default time survives.
class _BrainTimeDataSource final : public HdSampledDataSource {
public:
    HD_DECLARE_DATASOURCE(_BrainTimeDataSource);

    VtValue GetValue(Time) override { return VtValue(_globals.GetTime()); }

    bool GetContributingSampleTimesForInterval(Time, Time,
                                               std::vector<Time> *) override
    {
        // A trigger: invalidation comes from FlagAsTimeVarying.
        return false;
    }

private:
    explicit _BrainTimeDataSource(
        const UsdImagingDataSourceStageGlobals &globals)
        : _globals(globals)
    {
    }

    // The globals outlive every data source built from them.
    const UsdImagingDataSourceStageGlobals &_globals;
};

bool
_IsBrainRoot(UsdPrim const &prim)
{
    return prim.GetTypeName() == brainLoader::Tokens().BrainRoot;
}

} // namespace

class BrainImagingAdapter final : public UsdImagingAPISchemaAdapter {
public:
    TfTokenVector GetImagingSubprims(UsdPrim const &prim,
                                     TfToken const &appliedInstanceName) override
    {
        if (!appliedInstanceName.IsEmpty() || !_IsBrainRoot(prim))
            return {};
        // Data on the prim itself, never new prims.
        return {TfToken()};
    }

    TfToken GetImagingSubprimType(UsdPrim const &, TfToken const &,
                                  TfToken const &) override
    {
        return TfToken();
    }

    HdContainerDataSourceHandle GetImagingSubprimData(
        UsdPrim const &prim, TfToken const &subprim,
        TfToken const &appliedInstanceName,
        const UsdImagingDataSourceStageGlobals &stageGlobals) override
    {
        if (!subprim.IsEmpty() || !appliedInstanceName.IsEmpty() ||
            !_IsBrainRoot(prim))
            return nullptr;
        stageGlobals.FlagAsTimeVarying(
            prim.GetPath(),
            HdDataSourceLocator(brainImaging::BrainContainerToken(),
                                brainImaging::BrainTimeToken()));
        const TfToken names[2] = {brainImaging::BrainStageKeyToken(),
                                  brainImaging::BrainTimeToken()};
        const HdDataSourceBaseHandle values[2] = {
            HdRetainedTypedSampledDataSource<uint64_t>::New(
                brainImaging::KeyForStage(prim.GetStage())),
            _BrainTimeDataSource::New(stageGlobals)};
        return HdRetainedContainerDataSource::New(
            brainImaging::BrainContainerToken(),
            HdRetainedContainerDataSource::New(2, names, values));
    }

    HdDataSourceLocatorSet
    InvalidateImagingSubprim(UsdPrim const &, TfToken const &, TfToken const &,
                             TfTokenVector const &,
                             UsdImagingPropertyInvalidationType) override
    {
        // Edits to the brain's prims reach its SceneBrain through the
        // stage's own notices (SceneBrainOptions::trackChanges).
        return HdDataSourceLocatorSet();
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    TfType type = TfType::Define<BrainImagingAdapter,
                                 TfType::Bases<UsdImagingAPISchemaAdapter>>();
    type.SetFactory<UsdImagingAPISchemaAdapterFactory<BrainImagingAdapter>>();
}

PXR_NAMESPACE_CLOSE_SCOPE

namespace brainImaging {

namespace {

struct _Directory {
    std::mutex mutex;
    uint64_t next = 1;
    std::map<const pxr::UsdStage *, std::pair<uint64_t, pxr::UsdStagePtr>>
        byStage;
    std::map<uint64_t, pxr::UsdStagePtr> byKey;
};

_Directory &
Directory()
{
    // Holds weak pointers only, so its destruction at exit releases nothing.
    static _Directory directory;
    return directory;
}

} // namespace

uint64_t
KeyForStage(const pxr::UsdStagePtr &stage)
{
    if (!stage)
        return 0;
    _Directory &d = Directory();
    std::lock_guard<std::mutex> lock(d.mutex);
    auto found = d.byStage.find(stage.operator->());
    // A stage at the address of one that expired is a new stage.
    if (found != d.byStage.end() && found->second.second)
        return found->second.first;
    for (auto it = d.byKey.begin(); it != d.byKey.end();)
        it = it->second ? std::next(it) : d.byKey.erase(it);
    for (auto it = d.byStage.begin(); it != d.byStage.end();)
        it = it->second.second ? std::next(it) : d.byStage.erase(it);
    const uint64_t key = d.next++;
    d.byStage[stage.operator->()] = {key, stage};
    d.byKey[key] = stage;
    return key;
}

pxr::UsdStageRefPtr
FindStage(uint64_t key)
{
    _Directory &d = Directory();
    std::lock_guard<std::mutex> lock(d.mutex);
    const auto found = d.byKey.find(key);
    if (found == d.byKey.end() || !found->second)
        return nullptr;
    return pxr::UsdStageRefPtr(found->second);
}

} // namespace brainImaging
