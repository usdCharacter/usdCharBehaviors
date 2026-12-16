#ifndef USDBRAIN_TRANSLATORS_USD_CONTEXT_READER_H
#define USDBRAIN_TRANSLATORS_USD_CONTEXT_READER_H

/// Fills a TranslateContext from a stage, beside brainLoader::LoadBrain:
/// the brain:id and engine hints of every element the BrainPaths side
/// table names, the input profile (BrainInputMap and BrainInputContext,
/// which the scene walk skips), the Safety and HardwareBridge prims, the
/// stage's InteractionPoints, the rig's host input names and the stage's
/// upAxis and metersPerUnit. Reads only; writes nothing.

#include "brainLoader/loader.h"
#include "translators/core/translator.h"

#include <pxr/usd/usd/stage.h>

#include <string>
#include <vector>

namespace brainXlate {

struct ContextReadOptions {
    /// Overrides of the stage's metrics; empty / 0 keeps the stage's.
    std::string upAxis;
    double metersPerUnit = 0;
};

/// Fills \p context (keeping its options and previous manifest). \p rig may
/// be null. Problems that do not stop a translation (a binding naming a
/// prim that is not a channel) are appended to \p warnings.
void ReadTranslateContext(const pxr::UsdStagePtr &stage,
                          const brain::BrainDesc &desc,
                          const brainLoader::BrainPaths &paths,
                          const brainLoader::RigResolver *rig,
                          const ContextReadOptions &options,
                          TranslateContext *context,
                          std::vector<std::string> *warnings);

} // namespace brainXlate

#endif
