// The input scene index as an HdSceneIndexPlugin that usdRig's rigExec chain
// applies to its own input. UsdImaging gives two UsdImagingSceneIndexPlugins
// no defined order (it keeps them in a std::set<TfType>, ordered by TfType's
// internal pointer), so this is not one: it is registered for no renderer,
// and rigExec's chain finds it by the "rigExecUpstream" entry of this
// library's plugInfo and applies it, in that entry's order, before its first
// filter, handing it rigExecChainOutput.

#include "brainImaging/brainImaging.h"

#include <pxr/base/tf/registryManager.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>

PXR_NAMESPACE_OPEN_SCOPE

class BrainImagingInputSceneIndexPlugin final : public HdSceneIndexPlugin {
protected:
    HdSceneIndexBaseRefPtr
    _AppendSceneIndex(const HdSceneIndexBaseRefPtr &inputScene,
                      const HdContainerDataSourceHandle &inputArgs) override
    {
        return brainImaging::BrainInputSceneIndex::New(inputScene, inputArgs);
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<BrainImagingInputSceneIndexPlugin>();
}

PXR_NAMESPACE_CLOSE_SCOPE
