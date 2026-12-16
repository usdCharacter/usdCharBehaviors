// Everything of loader.h but the walk of one brain: finding and ordering
// the brains of a stage, diagnostics, and plugin registration.
#include "brainLoader/loader.h"

#include "brainLoader/schemaTokens.h"

#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/staticData.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usd/schemaRegistry.h>

#include <algorithm>
#include <cctype>
#include <map>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainLoader {

namespace {

// TfStaticData, as OpenUSD's own statics: built on first use (an atomic
// exchange), never destroyed, so no thread meets a torn-down token at exit.
TfStaticData<SchemaTokensType> _tokens;

TF_MAKE_STATIC_DATA(std::vector<SchemaTokenEntry>, _allSchemaTokens)
{
    *_allSchemaTokens = {
#define BRAINLOADER_PRIM(identifier, text)                                   \
    {SchemaTokenKind::PrimType, #identifier, text},
#define BRAINLOADER_PROP(identifier, text)                                   \
    {SchemaTokenKind::Property, #identifier, text},
#define BRAINLOADER_VALUE(identifier, text)                                  \
    {SchemaTokenKind::Value, #identifier, text},
#define BRAINLOADER_CONV(identifier, text)                                   \
    {SchemaTokenKind::Convention, #identifier, text},
#define BRAINLOADER_RIG(identifier, text)                                    \
    {SchemaTokenKind::Rig, #identifier, text},
#define BRAINLOADER_API(identifier, text)                                    \
    {SchemaTokenKind::ApiSchema, #identifier, text},
#define BRAINLOADER_NAMESPACE(identifier, text)                              \
    {SchemaTokenKind::Namespace, #identifier, text},
#define BRAINLOADER_BINDING(identifier, text)                                \
    {SchemaTokenKind::BindingProperty, #identifier, text},
        BRAINLOADER_PRIM_TYPE_TOKENS(BRAINLOADER_PRIM)
        BRAINLOADER_PROPERTY_TOKENS(BRAINLOADER_PROP)
        BRAINLOADER_VALUE_TOKENS(BRAINLOADER_VALUE)
        BRAINLOADER_CONVENTION_TOKENS(BRAINLOADER_CONV)
        BRAINLOADER_RIG_TOKENS(BRAINLOADER_RIG)
        BRAINLOADER_API_SCHEMA_TOKENS(BRAINLOADER_API)
        BRAINLOADER_NAMESPACE_TOKENS(BRAINLOADER_NAMESPACE)
        BRAINLOADER_BINDING_TOKENS(BRAINLOADER_BINDING)
#undef BRAINLOADER_API
#undef BRAINLOADER_NAMESPACE
#undef BRAINLOADER_BINDING
#undef BRAINLOADER_PRIM
#undef BRAINLOADER_PROP
#undef BRAINLOADER_VALUE
#undef BRAINLOADER_CONV
#undef BRAINLOADER_RIG
    };
}

} // namespace

const SchemaTokensType &
Tokens()
{
    return *_tokens;
}

const std::vector<SchemaTokenEntry> &
AllSchemaTokens()
{
    return *_allSchemaTokens;
}

const char *
SeverityName(Severity severity)
{
    switch (severity) {
    case Severity::Error: return "error";
    case Severity::Warning: return "warning";
    case Severity::Info: return "info";
    }
    return "unknown";
}

std::string
FormatDiagnostic(const LoadDiagnostic &diagnostic)
{
    const SdfPath &path = diagnostic.path;
    const std::string prim =
        path.IsEmpty() ? std::string("-") : path.GetPrimPath().GetString();
    const std::string property =
        path.IsPropertyPath() ? path.GetName() : std::string("-");
    return prim + ":" + property + ": " + SeverityName(diagnostic.severity) +
           " [" + diagnostic.code + "]: " + diagnostic.message;
}

bool
HasErrors(const std::vector<LoadDiagnostic> &diagnostics)
{
    for (const LoadDiagnostic &diagnostic : diagnostics)
        if (diagnostic.severity == Severity::Error)
            return true;
    return false;
}

namespace {

void
Add(std::vector<LoadDiagnostic> *diagnostics, Severity severity,
    const char *code, const SdfPath &path, const std::string &message)
{
    if (!diagnostics)
        return;
    LoadDiagnostic diagnostic;
    diagnostic.severity = severity;
    diagnostic.code = code;
    diagnostic.path = path;
    diagnostic.message = message;
    diagnostics->push_back(std::move(diagnostic));
}

/// Visits the prims at and under \p prim, not entering a BrainRoot.
template <class Visit>
void
VisitOutsideBrains(const UsdPrim &prim, const Visit &visit)
{
    if (!prim.IsPseudoRoot()) {
        visit(prim);
        if (prim.GetTypeName() == Tokens().BrainRoot)
            return;
    }
    for (const UsdPrim &child : prim.GetFilteredChildren(
             UsdTraverseInstanceProxies(UsdPrimDefaultPredicate)))
        VisitOutsideBrains(child, visit);
}

} // namespace

std::vector<SdfPath>
FindBrainRoots(const UsdStagePtr &stage, const SdfPath &under)
{
    std::vector<SdfPath> roots;
    if (!stage)
        return roots;
    const UsdPrim start = under.IsEmpty() || under == SdfPath::AbsoluteRootPath()
                              ? stage->GetPseudoRoot()
                              : stage->GetPrimAtPath(under);
    if (!start || (!start.IsPseudoRoot() && (!start.IsDefined() || !start.IsActive())))
        return roots;
    VisitOutsideBrains(start, [&roots](const UsdPrim &prim) {
        if (prim.GetTypeName() == Tokens().BrainRoot)
            roots.push_back(prim.GetPath());
    });
    return roots;
}

bool
LoadBrains(const UsdStagePtr &stage, const SdfPath &under,
           const RigResolverFor &resolverFor, LoadedBrains *out,
           std::vector<LoadDiagnostic> *diagnostics)
{
    std::vector<LoadDiagnostic> local;
    std::vector<LoadDiagnostic> &diags = diagnostics ? *diagnostics : local;
    const size_t before = diags.size();
    *out = LoadedBrains();
    if (!stage) {
        Add(&diags, Severity::Error, "no-brain", under, "there is no stage");
        return false;
    }
    const SchemaTokensType &t = Tokens();
    const std::vector<SdfPath> roots = FindBrainRoots(stage, under);
    const UsdPrim start = under.IsEmpty() || under == SdfPath::AbsoluteRootPath()
                              ? stage->GetPseudoRoot()
                              : stage->GetPrimAtPath(under);
    if (start)
        VisitOutsideBrains(start, [&](const UsdPrim &prim) {
            if (prim.GetTypeName() == t.BrainInteractionPoint)
                Add(&diags, Severity::Warning, "not-compiled", prim.GetPath(),
                    "not compiled in this version: BrainInteractionPoint (it "
                    "lives on a world prim and is not part of a brain "
                    "program: no program carries its interaction, approach, "
                    "radius, capacity or tags; a Sensor carries only its own "
                    "filter tags, which the host matches against the tags "
                    "it reads from the stage)");
        });

    // Load in visit order.
    std::vector<LoadedBrain> loaded(roots.size());
    std::map<SdfPath, size_t> indexOf;
    for (size_t i = 0; i < roots.size(); ++i) {
        indexOf[roots[i]] = i;
        SdfPath rig;
        if (const UsdPrim root = stage->GetPrimAtPath(roots[i])) {
            SdfPathVector targets;
            if (const UsdRelationship rel = root.GetRelationship(t.rig))
                rel.GetTargets(&targets);
            if (!targets.empty())
                rig = targets.front();
        }
        RigResolver *resolver = resolverFor ? resolverFor(roots[i], rig) : nullptr;
        loaded[i].ok = LoadBrain(stage, roots[i], resolver, &loaded[i].desc,
                                 &diags, &loaded[i].paths);
    }

    // Edges mind -> body, from every source that names an upstream brain.
    struct Edge {
        size_t body, mind;
        uint32_t source;
    };
    std::vector<Edge> edges;
    for (size_t body = 0; body < loaded.size(); ++body) {
        const BrainPaths &paths = loaded[body].paths;
        for (size_t s = 0; s < paths.upstream.size(); ++s) {
            if (paths.upstream[s].IsEmpty())
                continue;
            const auto found = indexOf.find(paths.upstream[s]);
            if (found == indexOf.end()) {
                Add(&diags, Severity::Error, "upstream-outside",
                    paths.sources[s].AppendProperty(t.upstream),
                    "brain:upstream targets <" + paths.upstream[s].GetString() +
                        ">, a BrainRoot that is not among the brains being "
                        "loaded" +
                        (under.IsEmpty() || under == SdfPath::AbsoluteRootPath()
                             ? std::string()
                             : " under <" + under.GetString() + ">"));
                continue;
            }
            edges.push_back({body, found->second, uint32_t(s)});
        }
    }

    // Kahn's algorithm; among the brains that are ready, visit order.
    std::vector<size_t> waiting(loaded.size(), 0);
    for (const Edge &edge : edges)
        ++waiting[edge.body];
    std::vector<size_t> order;
    std::vector<uint8_t> placed(loaded.size(), 0);
    for (;;) {
        size_t next = loaded.size();
        for (size_t i = 0; i < loaded.size() && next == loaded.size(); ++i)
            if (!placed[i] && waiting[i] == 0)
                next = i;
        if (next == loaded.size())
            break;
        placed[next] = 1;
        order.push_back(next);
        for (const Edge &edge : edges)
            if (edge.mind == next)
                --waiting[edge.body];
    }
    if (order.size() != loaded.size()) {
        // What is left waits on a cycle, or on a brain that does. A link
        // mind -> body is on a cycle when the body feeds, directly or
        // not, the mind.
        const auto feeds = [&](size_t from, size_t to) {
            std::vector<uint8_t> seen(loaded.size(), 0);
            std::vector<size_t> stack{from};
            while (!stack.empty()) {
                const size_t at = stack.back();
                stack.pop_back();
                if (at == to)
                    return true;
                if (seen[at])
                    continue;
                seen[at] = 1;
                for (const Edge &edge : edges)
                    if (edge.mind == at)
                        stack.push_back(edge.body);
            }
            return false;
        };
        for (const Edge &edge : edges)
            if (feeds(edge.body, edge.mind))
                Add(&diags, Severity::Error, "upstream-cycle",
                    loaded[edge.body].paths.sources[edge.source].AppendProperty(
                        t.upstream),
                    "brain:upstream links form a cycle: <" +
                        roots[edge.body].GetString() + "> is fed by <" +
                        roots[edge.mind].GetString() +
                        ">, which is fed, directly or not, by the first. A "
                        "mind ticks before the body it feeds, so no order "
                        "exists");
        order.clear();
        for (size_t i = 0; i < loaded.size(); ++i)
            order.push_back(i);
    }
    std::vector<size_t> position(loaded.size(), 0);
    for (size_t i = 0; i < order.size(); ++i)
        position[order[i]] = i;

    for (const Edge &edge : edges) {
        UpstreamLink link;
        link.body = position[edge.body];
        link.mind = position[edge.mind];
        link.source = edge.source;
        const brain::BrainDesc &mind = loaded[edge.mind].desc;
        const brain::BrainDesc &body = loaded[edge.body].desc;
        const SdfPath at =
            loaded[edge.body].paths.sources[edge.source].AppendProperty(
                t.upstream);
        for (size_t m = 0; m < mind.channels.size(); ++m) {
            if (mind.channels[m].direction != brain::ChannelDirection::Out)
                continue;
            for (size_t b = 0; b < body.channels.size(); ++b) {
                if (body.channels[b].direction != brain::ChannelDirection::In ||
                    body.channels[b].label != mind.channels[m].label)
                    continue;
                if (body.channels[b].type != mind.channels[m].type) {
                    Add(&diags, Severity::Error, "upstream-type", at,
                        "channel '" + body.channels[b].label + "' is " +
                            brain::ValueTypeName(mind.channels[m].type) +
                            " in the upstream brain <" +
                            roots[edge.mind].GetString() + "> and " +
                            brain::ValueTypeName(body.channels[b].type) +
                            " here");
                    continue;
                }
                link.channels.emplace_back(uint32_t(m), uint32_t(b));
            }
        }
        if (link.channels.empty() && loaded[edge.mind].ok && loaded[edge.body].ok)
            Add(&diags, Severity::Warning, "upstream-no-channel", at,
                "the upstream brain <" + roots[edge.mind].GetString() +
                    "> publishes no out channel with the name of an in "
                    "channel of this brain; the link feeds nothing");
        out->links.push_back(std::move(link));
    }
    std::stable_sort(out->links.begin(), out->links.end(),
                     [](const UpstreamLink &a, const UpstreamLink &b) {
                         return a.body != b.body ? a.body < b.body
                                                 : a.source < b.source;
                     });
    for (const size_t i : order)
        out->brains.push_back(std::move(loaded[i]));

    for (size_t i = before; i < diags.size(); ++i)
        if (diags[i].severity == Severity::Error)
            return false;
    return true;
}

std::vector<LoadDiagnostic>
MapCompileDiagnostics(const std::vector<brain::Diagnostic> &diagnostics,
                      const brain::BrainDesc &desc, const BrainPaths &paths)
{
    // How the compiler names each kind of prim, with where to look it up.
    struct Kind {
        const char *word;
        std::vector<const std::string *> labels;
        const std::vector<SdfPath> *paths;
    };
    std::vector<Kind> kinds;
    const auto add = [&kinds](const char *word, const auto &elements,
                              const std::vector<SdfPath> &where) {
        Kind kind;
        kind.word = word;
        kind.paths = &where;
        for (const auto &element : elements)
            kind.labels.push_back(&element.label);
        kinds.push_back(std::move(kind));
    };
    add("slot", desc.slots, paths.slots);
    add("source", desc.sources, paths.sources);
    add("channel", desc.channels, paths.channels);
    add("node", desc.nodes, paths.nodes);
    add("machine", desc.machines, paths.machines);
    add("state", desc.states, paths.states);
    add("transition", desc.transitions, paths.transitions);
    add("output", desc.outputs, paths.outputs);
    add("tap", desc.taps, paths.taps);
    add("sensor", desc.sensors, paths.sensors);
    add("goal", desc.goals, paths.goals);
    add("inertializer", desc.inertializers, paths.inertializers);
    add("safety", desc.safeties, paths.safeties);
    add("bridge", desc.bridges, paths.bridges);

    std::vector<LoadDiagnostic> mapped;
    for (const brain::Diagnostic &diagnostic : diagnostics) {
        LoadDiagnostic out;
        out.severity = diagnostic.severity == brain::Diagnostic::Severity::Error
                           ? Severity::Error
                           : Severity::Warning;
        out.code = diagnostic.code;
        out.message = diagnostic.message;
        out.path = paths.root;
        const std::string &message = diagnostic.message;
        size_t best = std::string::npos;
        for (const Kind &kind : kinds) {
            const std::string open = std::string(kind.word) + " '";
            for (size_t at = message.find(open); at != std::string::npos;
                 at = message.find(open, at + 1)) {
                if (at >= best)
                    break;
                if (at > 0 &&
                    std::isalnum(static_cast<unsigned char>(message[at - 1])))
                    continue;
                const size_t begin = at + open.size();
                const size_t end = message.find('\'', begin);
                if (end == std::string::npos)
                    break;
                const std::string label = message.substr(begin, end - begin);
                for (size_t i = 0;
                     i < kind.labels.size() && i < kind.paths->size(); ++i)
                    if (*kind.labels[i] == label) {
                        best = at;
                        out.path = (*kind.paths)[i];
                        break;
                    }
            }
        }
        // Point at the property the finding is about, where the code says
        // which one it is.
        const SchemaTokensType &t = Tokens();
        const std::string &code = diagnostic.code;
        if (out.path.IsPrimPath()) {
            if (code == "inner-rate" && out.path != paths.root)
                out.path = out.path.AppendProperty(t.rate);
            else if (code == "bridge-without-safety" && out.path != paths.root)
                out.path = out.path.AppendProperty(t.safety);
            else if (code == "no-inertializer" && out.path != paths.root)
                out.path = out.path.AppendProperty(t.blendMode);
            else if (out.path == paths.root &&
                     (code == "unused-manip-layer" ||
                      message.find("manip layer") != std::string::npos ||
                      message.find("manip commit") != std::string::npos))
                out.path = out.path.AppendProperty(t.manipLayer);
            else if (out.path == paths.root &&
                     message.find("inner rate") != std::string::npos)
                out.path = out.path.AppendProperty(t.innerRate);
        }
        mapped.push_back(std::move(out));
    }
    return mapped;
}

bool
CompileBrain(const brain::BrainDesc &desc, const BrainPaths &paths,
             brain::Program *program, std::vector<LoadDiagnostic> *diagnostics)
{
    std::vector<brain::Diagnostic> raw;
    const bool ok = brain::Compile(desc, program, &raw);
    if (diagnostics) {
        const std::vector<LoadDiagnostic> mapped =
            MapCompileDiagnostics(raw, desc, paths);
        diagnostics->insert(diagnostics->end(), mapped.begin(), mapped.end());
    }
    return ok;
}

bool
RegisterSchemaPlugin(const std::vector<std::string> &directories,
                     std::string *error)
{
    static const char kPlugin[] = "usdBrain";
    PlugRegistry &registry = PlugRegistry::GetInstance();
    std::string tried;
    if (!registry.GetPluginWithName(kPlugin)) {
        for (const std::string &directory : directories) {
            if (directory.empty())
                continue;
            tried += (tried.empty() ? "" : ", ") + directory;
            if (!TfIsFile(TfStringCatPaths(directory, "plugInfo.json")))
                continue;
            registry.RegisterPlugins(directory);
            if (registry.GetPluginWithName(kPlugin))
                break;
        }
    }
    if (!registry.GetPluginWithName(kPlugin)) {
        if (error)
            *error = "the usdBrain schema plugin is not registered and no "
                     "plugInfo.json for it was found" +
                     (tried.empty() ? std::string()
                                    : " in " + tried) +
                     "; pass the directory that holds it, or set "
                     "PXR_PLUGINPATH_NAME";
        return false;
    }
    if (!UsdSchemaRegistry::GetInstance().FindConcretePrimDefinition(
            Tokens().BrainRoot)) {
        if (error)
            *error = "the usdBrain plugin is registered, but the schema "
                     "registry has no BrainRoot: the plugin was registered "
                     "after OpenUSD's schema registry was first used. "
                     "Register it before opening any stage";
        return false;
    }
    return true;
}

} // namespace brainLoader
