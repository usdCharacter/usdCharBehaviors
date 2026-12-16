#ifndef BRAIN_LOADER_LOADER_H
#define BRAIN_LOADER_LOADER_H

/// The USD-bound scene walk: reads the prims under a BrainRoot on a
/// composed stage and fills the neutral brain::BrainDesc the compiler
/// takes. Every relationship is resolved here, once, to an index. Nothing
/// in this library writes to a stage or a layer.
///
/// Order. Prims are visited depth-first in composed child order
/// (UsdPrim::GetFilteredChildren with the default predicate and instance
/// proxies: active, loaded, defined, non-abstract prims), and each kind
/// of prim is numbered in that order. That order is the "authored order"
/// the compiler breaks ties by. Slots are numbered blackboard by
/// blackboard in visit order, and within one blackboard in the order
/// UsdPrim::GetAuthoredPropertiesInNamespace gives (dictionary order of
/// the names, or an authored property order). Relationship targets keep
/// their composed order. No unordered container is iterated.
///
/// Labels. Every label is the prim's path relative to the BrainRoot
/// ("Main/Ground/ToJump"), a slot's is "<Blackboard>.slot:<name>", and
/// the brain's own is the BrainRoot's path. A channel's label is its prim
/// name alone, because the channel name is what upstream binding matches.

#include "brainCompile/compile.h"
#include "brainCompile/desc.h"
#include "brainLoader/rigResolver.h"

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace brainLoader {

/// The authored format version (BrainRoot brain:formatVersion) this walk
/// reads. It versions the authored prims and conventions; the .brainexec
/// format has its own version (brain::kBrainFormatVersion), which the
/// walk always asks the compiler for.
inline constexpr int kAuthoredFormatVersion = 1;

enum class Severity : uint8_t { Error, Warning, Info };

const char *SeverityName(Severity severity);

/// One finding. \p code is a stable string (README.md lists them);
/// \p path is the prim or property it is about, empty for a finding about
/// the stage as a whole.
struct LoadDiagnostic {
    Severity severity = Severity::Error;
    std::string code;
    pxr::SdfPath path;
    std::string message;
};

/// "<prim path>:<property>: <severity> [<code>]: <message>", with "-" for
/// a missing prim path or property.
std::string FormatDiagnostic(const LoadDiagnostic &diagnostic);

bool HasErrors(const std::vector<LoadDiagnostic> &diagnostics);

/// Where each element of a BrainDesc came from: one path per element of
/// the array of the same name. A slot's and a slot write's path is the
/// slot attribute. \p upstream is parallel to \p sources: the BrainRoot a
/// source's brain:upstream names, or the empty path. An inertializer's
/// path is the BrainRoot's brain:inertializers property, where it was
/// named; \p inertializerOps is parallel to it: the rig op prim.
///
/// Beside the compiled elements: \p inputMaps and \p inputContexts, the
/// input profile's prims in visit order (not compiled; the translators
/// read them), and \p ids, the brain:id of every prim of the brain that
/// authors a non-empty one (the BrainRoot included), by prim path. The
/// compiled description carries labels, not ids; IdOf() looks one up.
struct BrainPaths {
    pxr::SdfPath root;
    pxr::SdfPath rig;
    std::vector<pxr::SdfPath> slots, sources, upstream, channels, nodes,
        slotWrites, machines, states, transitions, outputs, taps, sensors,
        goals, inertializers, inertializerOps, safeties, bridges;
    std::vector<pxr::SdfPath> inputMaps, inputContexts;
    std::map<pxr::SdfPath, std::string> ids;

    /// The brain:id of the prim of \p path (a property path names its
    /// prim), or empty.
    std::string IdOf(const pxr::SdfPath &path) const
    {
        const auto found = ids.find(path.GetPrimPath());
        return found == ids.end() ? std::string() : found->second;
    }
};

/// Walks the brain at \p brainRoot and fills \p desc.
///
/// \p resolver resolves rig targets; null for a brain bound to no rig,
/// which then may not name any rig target. With a resolver and a
/// brain:rig target, \p desc carries the resolver's pin and table sizes;
/// otherwise the pin is zero.
///
/// Every problem is appended to \p diagnostics, naming the prim and the
/// property; the walk does not stop at the first. Returns false when it
/// appended an Error; \p desc is then incomplete and must not be compiled.
/// \p paths, when given, receives the element-to-path side table.
///
/// Attributes are read at UsdTimeCode::Default(), or at the earliest time
/// sample where there is no default; an attribute with time samples gets
/// a "time-samples" warning, because samples are not compiled.
bool LoadBrain(const pxr::UsdStagePtr &stage, const pxr::SdfPath &brainRoot,
               RigResolver *resolver, brain::BrainDesc *desc,
               std::vector<LoadDiagnostic> *diagnostics,
               BrainPaths *paths = nullptr);

/// The BrainRoot prims at or under \p under (the absolute root for the
/// whole stage), in visit order. A BrainRoot's own subtree is not
/// searched: nested roots are a placement error LoadBrain reports.
std::vector<pxr::SdfPath> FindBrainRoots(const pxr::UsdStagePtr &stage,
                                         const pxr::SdfPath &under);

struct LoadedBrain {
    brain::BrainDesc desc;
    BrainPaths paths;
    /// False when the walk reported an error for this brain.
    bool ok = false;
};

/// Source \p source of brain \p body is fed by brain \p mind (both index
/// LoadedBrains::brains). \p channels pairs the mind's out channels with
/// the body's in channels of the same name: (mind channel, body channel).
struct UpstreamLink {
    size_t body = 0;
    uint32_t source = 0;
    size_t mind = 0;
    std::vector<std::pair<uint32_t, uint32_t>> channels;
};

struct LoadedBrains {
    /// In tick order: a mind before every body it feeds; brains with no
    /// link between them keep visit order.
    std::vector<LoadedBrain> brains;
    /// Sorted by (body, source).
    std::vector<UpstreamLink> links;
};

/// Gives the resolver for one brain; may return null (a brain bound to
/// no rig). \p rigPrim is the brain's brain:rig target, or empty.
using RigResolverFor = std::function<RigResolver *(
    const pxr::SdfPath &brainRoot, const pxr::SdfPath &rigPrim)>;

/// Loads every brain at or under \p under and orders them by their
/// IntentSource brain:upstream links. Errors beyond LoadBrain's: an
/// upstream cycle ("upstream-cycle", reported on every source of the
/// cycle; the brains are then returned in visit order), an upstream brain
/// outside \p under ("upstream-outside"), paired channels of different
/// types ("upstream-type"). A link that pairs no channel is a warning
/// ("upstream-no-channel"). Each BrainInteractionPoint under \p under
/// gets a "not-compiled" warning. Returns false when any error was
/// appended.
bool LoadBrains(const pxr::UsdStagePtr &stage, const pxr::SdfPath &under,
                const RigResolverFor &resolverFor, LoadedBrains *out,
                std::vector<LoadDiagnostic> *diagnostics);

/// Compiler diagnostics as load diagnostics: the compiler names a prim as
/// "<kind> '<label>'", and the first such name of a message gives the
/// path, through \p paths. A message that names nothing is about the
/// BrainRoot.
std::vector<LoadDiagnostic>
MapCompileDiagnostics(const std::vector<brain::Diagnostic> &diagnostics,
                      const brain::BrainDesc &desc, const BrainPaths &paths);

/// brain::Compile, with its diagnostics mapped and appended.
bool CompileBrain(const brain::BrainDesc &desc, const BrainPaths &paths,
                  brain::Program *program,
                  std::vector<LoadDiagnostic> *diagnostics);

/// Registers the usdBrain schema plugin unless it already is. Looks for
/// plugInfo.json in \p directories, in order, skipping empty entries and
/// directories without one. Call before the first stage is opened. False
/// with the reason when the plugin is not registered afterwards.
bool RegisterSchemaPlugin(const std::vector<std::string> &directories,
                          std::string *error);

} // namespace brainLoader

#endif
