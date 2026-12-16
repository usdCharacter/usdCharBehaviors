#include "translators/core/translator.h"

#include "translators/core/targets.h"

#include <algorithm>
#include <mutex>

namespace brainXlate {

BrainTranslator::~BrainTranslator() = default;

const char *
ElementKindName(ElementKind kind)
{
    switch (kind) {
    case ElementKind::Root: return "BrainRoot";
    case ElementKind::Source: return "IntentSource";
    case ElementKind::Channel: return "IntentChannel";
    case ElementKind::Slot: return "BlackboardSlot";
    case ElementKind::Node: return "LogicNode";
    case ElementKind::SlotWrite: return "SlotWrite";
    case ElementKind::Machine: return "StateMachine";
    case ElementKind::State: return "State";
    case ElementKind::Transition: return "Transition";
    case ElementKind::RigBinding: return "RigBinding";
    case ElementKind::LayerDrive: return "LayerDrive";
    case ElementKind::Locomotion: return "Locomotion";
    case ElementKind::Event: return "Event";
    case ElementKind::Tap: return "TapBinding";
    case ElementKind::Sensor: return "Sensor";
    case ElementKind::Goal: return "Goal";
    case ElementKind::Inertializer: return "Inertializer";
    case ElementKind::Safety: return "Safety";
    case ElementKind::HardwareBridge: return "HardwareBridge";
    case ElementKind::InputMap: return "InputMap";
    case ElementKind::InputBinding: return "InputBinding";
    case ElementKind::InputContext: return "InputContext";
    case ElementKind::InteractionPoint: return "InteractionPoint";
    }
    return "unknown";
}

const char *
PortableRuleName(PortableRule rule)
{
    switch (rule) {
    case PortableRule::StateMachine: return "StateMachine, State, Transition";
    case PortableRule::Input: return "IntentChannel, InputMap, InputContext";
    case PortableRule::LayerDrive: return "LayerDrive";
    case PortableRule::Blackboard: return "Blackboard";
    case PortableRule::BrainEvent: return "BrainEvent";
    case PortableRule::Locomotion: return "Locomotion";
    case PortableRule::LogicNode: return "LogicNode";
    case PortableRule::RigBinding: return "RigBinding";
    case PortableRule::RuntimeOnly:
        return "TapBinding, Sensor, Goal, InteractionPoint, Safety, "
               "HardwareBridge";
    case PortableRule::NotInTable: return "not in the portable-subset table";
    case PortableRule::Conventions: return "Conventions";
    case PortableRule::StableIds: return "Stable ids";
    case PortableRule::Target: return "target limit";
    }
    return "unknown";
}

const char *
ExportChangeKindName(ExportChange::Kind kind)
{
    switch (kind) {
    case ExportChange::Kind::Added: return "added";
    case ExportChange::Kind::Updated: return "updated";
    case ExportChange::Kind::Renamed: return "renamed";
    case ExportChange::Kind::Removed: return "removed";
    case ExportChange::Kind::Unchanged: return "unchanged";
    }
    return "unknown";
}

// --- report ------------------------------------------------------------------

namespace {

Json
EntryJson(const ReportEntry &entry)
{
    Json json = Json::Object();
    json.Set("kind", Json::String(ElementKindName(entry.kind)));
    json.Set("label", Json::String(entry.label));
    json.Set("id", Json::String(entry.id));
    json.Set("what", Json::String(entry.what));
    if (!entry.why.empty())
        json.Set("why", Json::String(entry.why));
    json.Set("rule", Json::String(PortableRuleName(entry.rule)));
    return json;
}

Json
Strings(const std::vector<std::string> &items)
{
    Json json = Json::Array();
    for (const std::string &item : items)
        json.Push(Json::String(item));
    return json;
}

std::string
EntryText(const ReportEntry &entry)
{
    std::string text = std::string(ElementKindName(entry.kind)) + " '" +
                       entry.label + "'";
    if (!entry.id.empty())
        text += " [" + entry.id + "]";
    if (!entry.what.empty())
        text += ": " + entry.what;
    if (!entry.why.empty())
        text += " -- " + entry.why;
    text += " (rule: " + std::string(PortableRuleName(entry.rule)) + ")";
    return text;
}

} // namespace

Json
ReportToJson(const TranslateReport &report)
{
    Json json = Json::Object();
    json.Set("report", Json::Int(1));
    json.Set("target", Json::String(report.target));
    json.Set("brain", Json::String(report.brain));
    json.Set("brainId", Json::String(report.brainId));
    json.Set("strict", Json::Bool(report.strict));
    json.Set("strictFailed", Json::Bool(report.strictFailed));
    json.Set("runPath", Json::Bool(!report.runPathRequired.empty()));
    const auto entries = [](const std::vector<ReportEntry> &list) {
        Json array = Json::Array();
        for (const ReportEntry &entry : list)
            array.Push(EntryJson(entry));
        return array;
    };
    json.Set("translated", entries(report.translated));
    json.Set("dropped", entries(report.dropped));
    json.Set("lossy", entries(report.lossy));
    json.Set("unverified", Strings(report.unverified));
    json.Set("runPathRequired", Strings(report.runPathRequired));
    Json changes = Json::Array();
    for (const ExportChange &change : report.changes) {
        Json item = Json::Object();
        item.Set("change", Json::String(ExportChangeKindName(change.kind)));
        item.Set("id", Json::String(change.id));
        item.Set("asset", Json::String(change.asset));
        item.Set("object", Json::String(change.object));
        if (!change.before.empty())
            item.Set("before", Json::String(change.before));
        changes.Push(std::move(item));
    }
    json.Set("changes", std::move(changes));
    json.Set("notes", Strings(report.notes));
    json.Set("errors", Strings(report.errors));
    return json;
}

std::string
WriteReportJson(const TranslateReport &report)
{
    return ReportToJson(report).Write(true);
}

std::string
WriteReportText(const TranslateReport &report)
{
    std::string text = "brainxlate report: brain '" + report.brain + "'";
    if (!report.brainId.empty())
        text += " [" + report.brainId + "]";
    text += " -> " + report.target + "\n";
    if (report.strictFailed)
        text += "FAILED: --strict and " + std::to_string(report.dropped.size()) +
                " element(s) would be dropped\n";
    if (!report.runPathRequired.empty())
        text += "RUN PATH: this character needs ops the engine cannot "
                "evaluate; ship it with the engine plugin (phase 1)\n";
    const auto section = [&](const char *title,
                             const std::vector<ReportEntry> &list) {
        text += std::string(title) + " (" + std::to_string(list.size()) + ")\n";
        for (const ReportEntry &entry : list)
            text += "  " + EntryText(entry) + "\n";
    };
    const auto lines = [&](const char *title,
                           const std::vector<std::string> &list) {
        text += std::string(title) + " (" + std::to_string(list.size()) + ")\n";
        for (const std::string &line : list)
            text += "  " + line + "\n";
    };
    section("translated", report.translated);
    section("dropped", report.dropped);
    section("lossy", report.lossy);
    lines("unverified assumptions", report.unverified);
    lines("run path required by", report.runPathRequired);
    text += "re-export changes (" + std::to_string(report.changes.size()) + ")\n";
    for (const ExportChange &change : report.changes) {
        text += "  " + std::string(ExportChangeKindName(change.kind)) + " " +
                change.id + " -> " + change.asset + " " + change.object;
        if (!change.before.empty())
            text += " (was " + change.before + ")";
        text += "\n";
    }
    lines("notes", report.notes);
    lines("errors", report.errors);
    return text;
}

// --- manifest ----------------------------------------------------------------

const ManifestEntry *
ExportManifest::Find(const std::string &id) const
{
    const auto it = std::lower_bound(
        entries.begin(), entries.end(), id,
        [](const ManifestEntry &entry, const std::string &key) {
            return entry.id < key;
        });
    return it != entries.end() && it->id == id ? &*it : nullptr;
}

std::string
WriteManifest(const ExportManifest &manifest)
{
    Json json = Json::Object();
    json.Set("usdbrainExport", Json::Int(1));
    json.Set("target", Json::String(manifest.target));
    json.Set("brainId", Json::String(manifest.brainId));
    json.Set("assets", Strings(manifest.assets));
    Json entries = Json::Array();
    for (const ManifestEntry &entry : manifest.entries) {
        Json item = Json::Object();
        item.Set("id", Json::String(entry.id));
        item.Set("kind", Json::String(entry.kind));
        item.Set("label", Json::String(entry.label));
        item.Set("asset", Json::String(entry.asset));
        item.Set("object", Json::String(entry.object));
        entries.Push(std::move(item));
    }
    json.Set("entries", std::move(entries));
    return json.Write(true);
}

bool
ParseManifest(const std::string &text, ExportManifest *out, std::string *error)
{
    Json json;
    if (!ParseJson(text, &json, error))
        return false;
    if (!json.IsObject() || json.Get("usdbrainExport").AsNumber() != 1) {
        *error = "not a usdBrain export manifest (version 1)";
        return false;
    }
    ExportManifest manifest;
    manifest.target = json.Get("target").AsString();
    manifest.brainId = json.Get("brainId").AsString();
    for (const Json &asset : json.Get("assets").Items())
        manifest.assets.push_back(asset.AsString());
    for (const Json &item : json.Get("entries").Items()) {
        ManifestEntry entry;
        entry.id = item.Get("id").AsString();
        entry.kind = item.Get("kind").AsString();
        entry.label = item.Get("label").AsString();
        entry.asset = item.Get("asset").AsString();
        entry.object = item.Get("object").AsString();
        manifest.entries.push_back(std::move(entry));
    }
    std::sort(manifest.entries.begin(), manifest.entries.end(),
              [](const ManifestEntry &a, const ManifestEntry &b) {
                  return a.id < b.id;
              });
    std::sort(manifest.assets.begin(), manifest.assets.end());
    *out = std::move(manifest);
    return true;
}

// --- registry ----------------------------------------------------------------

namespace {

struct Registry {
    std::mutex mutex;
    std::vector<std::unique_ptr<BrainTranslator>> translators;
    bool builtins = false;
};

Registry &
GetRegistry()
{
    static Registry registry;
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (!registry.builtins) {
        registry.builtins = true;
        registry.translators.push_back(MakeOmniverseTranslator());
        registry.translators.push_back(MakeGodotTranslator());
        registry.translators.push_back(MakeUnityTranslator());
        registry.translators.push_back(MakeUnrealTranslator());
    }
    return registry;
}

} // namespace

std::vector<const BrainTranslator *>
GetTranslators()
{
    Registry &registry = GetRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    std::vector<const BrainTranslator *> out;
    for (const auto &translator : registry.translators)
        out.push_back(translator.get());
    return out;
}

const BrainTranslator *
FindTranslator(std::string_view target)
{
    for (const BrainTranslator *translator : GetTranslators())
        if (target == translator->Target())
            return translator;
    return nullptr;
}

bool
RegisterTranslator(std::unique_ptr<BrainTranslator> translator)
{
    if (!translator)
        return false;
    Registry &registry = GetRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    for (const auto &existing : registry.translators)
        if (std::string_view(existing->Target()) == translator->Target())
            return false;
    registry.translators.push_back(std::move(translator));
    return true;
}

} // namespace brainXlate
