#ifndef USDBRAIN_TRANSLATORS_CORE_TRANSLATOR_H
#define USDBRAIN_TRANSLATORS_CORE_TRANSLATOR_H

/// Phase 2 of the design: translators that write an engine's own assets
/// from an authored brain, so no brain runtime ships. Every translator
/// implements BrainTranslator: the target it writes, the prim kinds it
/// supports, and Translate, which takes the neutral brain description
/// (brain::BrainDesc) plus a TranslateContext and returns in-memory
/// assets and a TranslateReport. Nothing here touches the file system;
/// the brainxlate tool writes the assets.
///
/// BrainDesc holds indices and labels, not USD paths, ids or engine
/// hints. TranslateContext carries what a translator needs beside it,
/// keyed by the same indices: each element's brain:id, its prim path as
/// text, the engine hint values, the optional input profile (which the
/// scene walk skips by design), the rig's host input names, and the
/// stage's upAxis and metersPerUnit. translators/usd/contextReader.h fills
/// it from a stage; a test can fill it by hand.

#include "brainCompile/desc.h"
#include "translators/core/json.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace brainXlate {

/// The kinds of authored brain elements a report talks about. A BrainDesc
/// array, an input profile prim, or a prim kind the description does not
/// carry (InteractionPoint).
enum class ElementKind : uint8_t {
    Root,
    Source,
    Channel,
    Slot,
    Node,
    SlotWrite,
    Machine,
    State,
    Transition,
    RigBinding,
    LayerDrive,
    Locomotion,
    Event,
    Tap,
    Sensor,
    Goal,
    Inertializer,
    Safety,
    HardwareBridge,
    InputMap,
    InputBinding,
    InputContext,
    InteractionPoint,
};
inline constexpr int kElementKindCount = 23;

/// "StateMachine", "Transition", ...: the prim kind as the spec names it.
const char *ElementKindName(ElementKind kind);

/// The row of the spec's portable-subset table (or rule of "Rules every
/// translator follows") that decided a report entry.
enum class PortableRule : uint8_t {
    StateMachine,  // StateMachine, State, Transition
    Input,         // IntentChannel, InputMap, InputContext
    LayerDrive,
    Blackboard,
    BrainEvent,
    Locomotion,    // capsule and rootMotion only
    LogicNode,     // comparisons and boolean logic only
    RigBinding,    // only where the rig maps ("The rig is the limit")
    RuntimeOnly,   // TapBinding, Sensor, Goal, InteractionPoint, Safety, HardwareBridge
    NotInTable,    // a prim the table does not list (IntentSource, Inertializer)
    Conventions,
    StableIds,
    Target,        // what one engine cannot express, beyond the table
};

const char *PortableRuleName(PortableRule rule);

enum class AssetKind : uint8_t { Text, Binary };

/// One file a translator produces. \p path is relative to the output
/// directory, '/'-separated, never absolute and never containing "..".
struct Asset {
    std::string path;
    std::string bytes;
    AssetKind kind = AssetKind::Text;
    /// What the asset is, for the report: "AnimationTree", "InputMap", ...
    std::string role;
};

/// One line of a report about one authored element.
struct ReportEntry {
    ElementKind kind = ElementKind::Root;
    uint32_t index = 0;   // into the BrainDesc array of that kind
    std::string label;    // the element's BrainDesc label
    std::string id;       // its brain:id, empty when unknown
    std::string what;     // translated: the engine object; else what changed
    std::string why;      // dropped and lossy: the reason
    PortableRule rule = PortableRule::StateMachine;
};

/// What a re-export changed against the previous export's manifest.
struct ExportChange {
    enum class Kind : uint8_t { Added, Updated, Renamed, Removed, Unchanged };
    Kind kind = Kind::Added;
    std::string id;
    std::string asset;   // the asset path (kept from the previous export)
    std::string object;  // the engine object name now
    std::string before;  // Renamed: the label before; Removed: the object
};

const char *ExportChangeKindName(ExportChange::Kind kind);

/// Every export says what it did with every element. With strict on, a
/// non-empty \p dropped list fails the export (Translate returns false and
/// \p strictFailed is set) and no asset is returned.
struct TranslateReport {
    std::string target;
    std::string brain;    // the BrainDesc label
    std::string brainId;
    std::vector<ReportEntry> translated;
    std::vector<ReportEntry> dropped;
    /// Kept, but with a meaning that changed (timestamps dropped, a write
    /// that now lands at another time, an approximated blend).
    std::vector<ReportEntry> lossy;
    /// Assumptions about the target that nothing here could verify; each
    /// names where it is used.
    std::vector<std::string> unverified;
    /// "The rig is the limit": the ops or targets a character needs that
    /// the engine cannot evaluate. Non-empty means this character must use
    /// the run path.
    std::vector<std::string> runPathRequired;
    std::vector<ExportChange> changes;
    std::vector<std::string> notes;
    std::vector<std::string> errors;
    bool strict = false;
    bool strictFailed = false;
};

/// The report as text, one entry per line, sections in a fixed order.
std::string WriteReportText(const TranslateReport &report);
/// The report as JSON.
Json ReportToJson(const TranslateReport &report);
std::string WriteReportJson(const TranslateReport &report);

/// The sidecar manifest of one output directory,
/// <out>/.usdbrain_export.json: per brain:id the asset it went to and the
/// object inside the asset, so a re-export updates the same object in
/// place (keeping its engine name even when the prim was renamed) and can
/// say what was renamed or removed.
struct ManifestEntry {
    std::string id;
    std::string kind;    // ElementKindName
    std::string label;   // the BrainDesc label at export time
    std::string asset;   // relative path of the asset that holds it
    std::string object;  // the engine object name or id inside the asset
};

struct ExportManifest {
    std::string target;
    std::string brainId;
    /// Sorted by id.
    std::vector<ManifestEntry> entries;
    /// Every asset path written, sorted.
    std::vector<std::string> assets;

    const ManifestEntry *Find(const std::string &id) const;
};

inline constexpr const char *kManifestFileName = ".usdbrain_export.json";

std::string WriteManifest(const ExportManifest &manifest);
bool ParseManifest(const std::string &text, ExportManifest *out,
                   std::string *error);

/// Per-element facts the BrainDesc does not carry.
struct ElementInfo {
    std::string id;    // brain:id; empty when not authored
    std::string path;  // the prim (or slot attribute) path, as text
    /// Engine hints from the per-engine applied API schemas, keyed
    /// "<engine>:<name>" ("godot:assetPath", "unreal:gameplayTag"). Every
    /// authored attribute of the brain:<engine>: namespace is carried.
    std::map<std::string, std::string> hints;
};

/// One applied BrainInputBindingAPI instance of a BrainInputMap.
struct InputBindingInfo {
    std::string name;           // the instance name
    std::string device;         // brain:binding:<n>:device
    std::string trigger = "value";
    float deadzone = 0.15f, holdTime = 0.3f, tapTime = 0.2f;
    std::vector<std::string> modifiers;
    uint32_t channel = brain::kNone; // BrainDesc channel index
    uint32_t context = brain::kNone; // index into TranslateContext::inputContexts
};

struct InputMapInfo {
    std::string label;          // path relative to the BrainRoot
    ElementInfo info;
    std::vector<InputBindingInfo> bindings;
};

struct InputContextInfo {
    std::string label;
    ElementInfo info;
    int32_t priority = 0;
    bool consumes = true;
    bool active = false;
    uint32_t activeWhen = brain::kNone; // BrainDesc channel index
};

/// What a run asks of the translator.
struct TranslateOptions {
    /// Fail instead of dropping anything.
    bool strict = false;
    /// The base name of the files written; empty derives it from the
    /// BrainRoot's hint asset path or its label.
    std::string baseName;
};

/// Everything a translator reads beside the BrainDesc. Arrays are parallel
/// to the BrainDesc arrays of the same name; an empty array means "not
/// known" (a hand-built context), and the translator then derives ids from
/// labels and says so in the report.
struct TranslateContext {
    TranslateOptions options;

    ElementInfo root;
    std::vector<ElementInfo> sources, channels, slots, nodes, slotWrites,
        machines, states, transitions, outputs, taps, sensors, goals,
        inertializers, safeties, bridges;
    /// The optional input profile, read from the stage by the context
    /// reader: the scene walk skips it.
    std::vector<InputMapInfo> inputMaps;
    std::vector<InputContextInfo> inputContexts;
    /// BrainInteractionPoint prims on the stage, by path; never compiled.
    std::vector<std::string> interactionPoints;
    /// Host input names of the rig the indices were resolved against.
    std::vector<std::string> rigInputNames;

    /// The stage's conventions: "Y" or "Z", and metres per stage unit.
    std::string upAxis = "Y";
    double metersPerUnit = 1;
    /// False when neither the stage nor an override gave them; the
    /// translator then reports the fallback it used.
    bool stageMetricsKnown = false;

    /// The manifest of a previous export into the same directory, when
    /// there is one; ids are matched against it.
    bool hasPrevious = false;
    ExportManifest previous;
    /// The current bytes of the previous export's assets that are still on
    /// disk, by relative path, for translators that update an asset in
    /// place and keep what they did not write (the Omniverse translator
    /// keeps OmniGraph nodes it does not know).
    std::map<std::string, std::string> existingAssets;
};

/// The output of one Translate.
struct TranslateResult {
    std::vector<Asset> assets; // sorted by path
    TranslateReport report;
    ExportManifest manifest;
};

/// One engine's translator.
class BrainTranslator {
public:
    virtual ~BrainTranslator();
    /// The target id: "godot", "unity", "unreal", "omniverse".
    virtual const char *Target() const = 0;
    /// The prim kinds this translator turns into engine assets (fully or
    /// partly); everything else is reported as dropped.
    virtual std::vector<ElementKind> SupportedKinds() const = 0;
    /// Translates \p desc. Always fills \p result->report. Returns false
    /// when the export failed (an error, or a drop under strict); the
    /// assets are then empty.
    virtual bool Translate(const brain::BrainDesc &desc,
                           const TranslateContext &context,
                           TranslateResult *result) const = 0;
};

/// The translators, built-ins first, in registration order. Thread-safe.
std::vector<const BrainTranslator *> GetTranslators();
/// Null when no translator writes \p target.
const BrainTranslator *FindTranslator(std::string_view target);
/// Adds a translator; false when its target is taken.
bool RegisterTranslator(std::unique_ptr<BrainTranslator> translator);

} // namespace brainXlate

#endif
