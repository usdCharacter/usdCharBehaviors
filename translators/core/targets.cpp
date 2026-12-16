#include "translators/core/targets.h"

#include "translators/core/conventions.h"

#include <algorithm>
#include <set>

namespace brainXlate {

std::string
AssetStem(const brain::BrainDesc &desc, const TranslateContext &context,
          const char *engine)
{
    const auto hint = context.root.hints.find(std::string(engine) + ":assetPath");
    if (hint != context.root.hints.end() && !hint->second.empty()) {
        std::string path = hint->second;
        for (const char *prefix : {"res://", "Assets/", "/Game/", "omniverse://"})
            if (path.rfind(prefix, 0) == 0)
                path = path.substr(std::string(prefix).size());
        while (!path.empty() && path[0] == '/')
            path = path.substr(1);
        const size_t slash = path.rfind('/');
        const size_t dot = path.rfind('.');
        if (dot != std::string::npos &&
            (slash == std::string::npos || dot > slash))
            path = path.substr(0, dot);
        // Keep it inside the output directory.
        std::string clean;
        size_t start = 0;
        while (start <= path.size()) {
            size_t end = path.find('/', start);
            if (end == std::string::npos)
                end = path.size();
            const std::string part = path.substr(start, end - start);
            if (!part.empty() && part != "." && part != "..") {
                if (!clean.empty())
                    clean += '/';
                clean += Identifier(part);
            }
            start = end + 1;
        }
        if (!clean.empty())
            return clean;
    }
    if (!context.options.baseName.empty())
        return Identifier(context.options.baseName);
    return Identifier(LabelTail(desc.label, 2));
}

void
ModelManifestEntries(const PortableBrain &brain, const std::string &asset,
                     std::vector<ManifestEntry> *entries)
{
    const auto add = [&](const std::string &id, const char *kind,
                         const std::string &label, const std::string &object) {
        ManifestEntry entry;
        entry.id = id;
        entry.kind = kind;
        entry.label = label;
        entry.asset = asset;
        entry.object = object;
        entries->push_back(std::move(entry));
    };
    for (const Param &p : brain.params)
        add(p.id, "BlackboardSlot", p.label, p.name);
    if (brain.machine.present) {
        add(brain.machine.id, "StateMachine", brain.machine.label,
            brain.machine.name);
        for (const FlatState &s : brain.machine.states)
            add(s.id, "State", s.label, s.name);
        for (const FlatTransition &t : brain.machine.transitions)
            add(t.id, "Transition", t.label, t.name);
    }
    for (const PLayer &l : brain.layers)
        add(l.id, "LayerDrive", l.label, l.name);
    for (const PEvent &e : brain.events)
        add(e.id, "Event", e.label, e.name);
    for (const PLocomotion &l : brain.locomotion)
        add(l.id, "Locomotion", l.label, l.name);
    for (const PRigTarget &r : brain.rigTargets)
        add(r.id, "RigBinding", r.label, r.name);
    for (const PAction &a : brain.actions)
        add(a.id, "IntentChannel", a.label, a.name);
    for (const PContext &c : brain.contexts)
        add(c.id, "InputContext", c.label, c.name);
}

bool
FinishTranslate(const TranslateContext &context, const char *target,
                std::vector<ManifestEntry> entries, TranslateResult *result)
{
    TranslateReport &report = result->report;
    report.target = target;
    report.strict = context.options.strict;
    std::sort(result->assets.begin(), result->assets.end(),
              [](const Asset &a, const Asset &b) { return a.path < b.path; });

    // Duplicate ids keep the first entry (an id authored twice is an
    // authoring error the validator reports).
    std::stable_sort(entries.begin(), entries.end(),
                     [](const ManifestEntry &a, const ManifestEntry &b) {
                         return a.id < b.id;
                     });
    std::vector<ManifestEntry> unique;
    for (ManifestEntry &entry : entries)
        if (unique.empty() || unique.back().id != entry.id)
            unique.push_back(std::move(entry));
        else
            report.notes.push_back("id '" + entry.id +
                                   "' is used by more than one element; the "
                                   "first one keeps it");

    ExportManifest &manifest = result->manifest;
    manifest.target = target;
    manifest.brainId = report.brainId.empty() ? "label:" + report.brain
                                              : report.brainId;
    manifest.entries = std::move(unique);
    manifest.assets.clear();
    for (const Asset &asset : result->assets)
        manifest.assets.push_back(asset.path);

    if (context.hasPrevious) {
        const ExportManifest &previous = context.previous;
        if (previous.target != target || previous.brainId != manifest.brainId)
            report.notes.push_back(
                "the previous export in this directory is of brain '" +
                previous.brainId + "' to " + previous.target +
                "; ids are matched anyway");
        std::set<std::string> now;
        for (const ManifestEntry &entry : manifest.entries) {
            now.insert(entry.id);
            ExportChange change;
            change.id = entry.id;
            change.asset = entry.asset;
            change.object = entry.object;
            const ManifestEntry *before = previous.Find(entry.id);
            if (!before) {
                change.kind = ExportChange::Kind::Added;
            } else if (before->label != entry.label) {
                change.kind = ExportChange::Kind::Renamed;
                change.before = before->label;
            } else {
                change.kind = ExportChange::Kind::Updated;
            }
            if (change.kind != ExportChange::Kind::Updated)
                report.changes.push_back(std::move(change));
        }
        size_t updated = 0;
        for (const ManifestEntry &entry : manifest.entries)
            if (previous.Find(entry.id) &&
                previous.Find(entry.id)->label == entry.label)
                ++updated;
        for (const ManifestEntry &entry : previous.entries) {
            if (now.count(entry.id))
                continue;
            ExportChange change;
            change.kind = ExportChange::Kind::Removed;
            change.id = entry.id;
            change.asset = entry.asset;
            change.before = entry.object;
            report.changes.push_back(std::move(change));
        }
        for (const std::string &asset : previous.assets)
            if (!std::binary_search(manifest.assets.begin(),
                                    manifest.assets.end(), asset))
                report.notes.push_back("asset '" + asset +
                                       "' of the previous export is no longer "
                                       "written; it is left in place");
        report.notes.push_back(std::to_string(updated) +
                               " element(s) updated in place by id");
    }

    if (!report.errors.empty()) {
        result->assets.clear();
        return false;
    }
    if (context.options.strict && !report.dropped.empty()) {
        report.strictFailed = true;
        result->assets.clear();
        return false;
    }
    return true;
}

Json
ExprJson(const Expr &e, const PortableBrain &brain)
{
    using K = Expr::Kind;
    Json out = Json::Object();
    const auto name = [&](uint32_t p) {
        return Json::String(p < brain.params.size() ? brain.params[p].name : "_");
    };
    switch (e.kind) {
    case K::True: out.Set("op", Json::String("always")); return out;
    case K::False: out.Set("op", Json::String("never")); return out;
    case K::Param: out.Set("param", name(e.param)); return out;
    case K::Number: out.Set("value", Json::Number(double(e.number))); return out;
    case K::Cmp: {
        out.Set("op", Json::String(CmpOpSymbol(e.op)));
        // Normalised to parameter op (value | other).
        const Expr *a = &e.args[0], *b = &e.args[1];
        CmpOp op = e.op;
        if (a->kind == K::Number && b->kind == K::Param) {
            std::swap(a, b);
            static const CmpOp mirror[6] = {CmpOp::Greater, CmpOp::GreaterEqual,
                                            CmpOp::Less, CmpOp::LessEqual,
                                            CmpOp::Equal, CmpOp::NotEqual};
            op = mirror[int(op)];
            out.Set("op", Json::String(CmpOpSymbol(op)));
        }
        if (a->kind == K::Number) {
            out.Set("constantA", Json::Number(double(a->number)));
        } else {
            out.Set("param", name(a->param));
        }
        if (b->kind == K::Number)
            out.Set("value", Json::Number(double(b->number)));
        else
            out.Set("other", name(b->param));
        return out;
    }
    case K::Not:
    case K::And:
    case K::Or:
    case K::Xor: {
        out.Set("op", Json::String(e.kind == K::Not   ? "not"
                                   : e.kind == K::And ? "and"
                                   : e.kind == K::Or  ? "or"
                                                      : "xor"));
        Json args = Json::Array();
        for (const Expr &arg : e.args)
            args.Push(ExprJson(arg, brain));
        out.Set("args", args);
        return out;
    }
    }
    return out;
}

void
ReportOversizedEvents(const PortableBrain &brain, TranslateReport *report)
{
    for (const PEvent &e : brain.events) {
        if (e.externalTrigger)
            continue;
        std::vector<std::vector<Literal>> dnf;
        if (ToDnf(e.trigger, kEventDnfTerms, &dnf))
            continue;
        auto &translated = report->translated;
        translated.erase(
            std::remove_if(translated.begin(), translated.end(),
                           [&](const ReportEntry &t) {
                               return t.kind == ElementKind::Event &&
                                      t.index == e.output;
                           }),
            translated.end());
        report->dropped.push_back(
            {ElementKind::Event, e.output, e.label, e.id, "not translated",
             "its trigger needs more than " + std::to_string(kEventDnfTerms) +
                 " terms in disjunctive normal form; the glue would never "
                 "fire it",
             PortableRule::Target});
    }
}

Json
GlueDataJson(const brain::BrainDesc &desc, const PortableBrain &brain,
             const std::string &engine)
{
    const FlatMachine &fm = brain.machine;
    const auto stateLabel = [&](uint32_t s) { return Json::String(desc.states[s].label); };
    const auto holders = [&](const Holders &h) {
        Json item = Json::Object();
        item.Set("always", Json::Bool(h.always));
        Json hold = Json::Array(), exit = Json::Array();
        for (uint32_t s : h.hold)
            hold.Push(stateLabel(s));
        for (uint32_t s : h.onExit)
            exit.Push(stateLabel(s));
        item.Set("hold", hold);
        item.Set("onExit", exit);
        return item;
    };
    Json g = Json::Object();
    g.Set("tickRate", Json::Number(brain.tickRate));
    Json states = Json::Array();
    for (const FlatState &s : fm.states) {
        Json item = Json::Object();
        item.Set("name", Json::String(s.name));
        item.Set("label", Json::String(s.label));
        item.Set("id", Json::String(s.id));
        Json chain = Json::Array();
        for (uint32_t ds : s.chain)
            chain.Push(stateLabel(ds));
        item.Set("chain", chain);
        states.Push(item);
    }
    g.Set("states", states);
    g.Set("initial", Json::Int(fm.present && fm.initial != kNone ? int64_t(fm.initial) : -1));
    Json params = Json::Array();
    for (const Param &p : brain.params) {
        Json item = Json::Object();
        item.Set("name", Json::String(p.name));
        item.Set("label", Json::String(p.label));
        item.Set("id", Json::String(p.id));
        item.Set("type", Json::String(brain::ValueTypeName(p.type)));
        item.Set("feed", Json::String(ParamFeedName(p.feed)));
        Json initial = Json::Array();
        const int n = brain::ValueTypeFloatCount(p.type);
        for (int k = 0; k < std::max(1, n); ++k)
            initial.Push(Json::Number(n ? double(p.initial.f[k]) : double(p.initial.i)));
        item.Set("initial", initial);
        params.Push(item);
    }
    g.Set("parameters", params);
    Json actions = Json::Array();
    for (const PAction &a : brain.actions) {
        if (a.param == kNone)
            continue;
        Json item = Json::Object();
        item.Set("name", Json::String(a.name));
        item.Set("label", Json::String(a.label));
        item.Set("parameter", Json::String(brain.params[a.param].name));
        item.Set("type", Json::String(brain::ValueTypeName(a.type)));
        Json def = Json::Array();
        const int n = brain::ValueTypeFloatCount(a.type);
        for (int k = 0; k < std::max(1, n); ++k)
            def.Push(Json::Number(n ? double(a.defaultValue.f[k]) : double(a.defaultValue.i)));
        item.Set("default", def);
        item.Set("hasRange", Json::Bool(a.hasRange));
        item.Set("rangeMin", Json::Number(a.rangeMin));
        item.Set("rangeMax", Json::Number(a.rangeMax));
        actions.Push(item);
    }
    g.Set("actions", actions);
    Json layers = Json::Array();
    for (const PLayer &l : brain.layers) {
        Json item = Json::Object();
        item.Set("name", Json::String(l.name));
        item.Set("label", Json::String(l.label));
        item.Set("id", Json::String(l.id));
        item.Set("source", Json::String(l.sourceParam == kNone ? "" : brain.params[l.sourceParam].name));
        item.Set("value", Json::Number(l.value));
        item.Set("rangeMin", Json::Number(l.rangeMin));
        item.Set("rangeMax", Json::Number(l.rangeMax));
        item.Set("fadeTicks", Json::Int(l.fadeTicks));
        item.Set("holders", holders(l.holders));
        layers.Push(item);
    }
    g.Set("layers", layers);
    Json events = Json::Array();
    for (const PEvent &e : brain.events) {
        Json item = Json::Object();
        item.Set("name", Json::String(e.name));
        item.Set("label", Json::String(e.label));
        item.Set("id", Json::String(e.id));
        std::vector<std::vector<Literal>> dnf;
        Json terms = Json::Array();
        if (ToDnf(e.trigger, kEventDnfTerms, &dnf))
            for (const auto &term : dnf) {
                Json literals = Json::Array();
                for (const Literal &l : term) {
                    Json lj = Json::Object();
                    if (l.kind == Literal::Kind::BoolParam) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(l.value ? "true" : "false"));
                    } else if (l.kind == Literal::Kind::CmpConst) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(CmpOpSymbol(l.op)));
                        lj.Set("value", Json::Number(double(l.number)));
                    } else if (l.kind == Literal::Kind::CmpParams) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(CmpOpSymbol(l.op)));
                        lj.Set("other", Json::String(brain.params[l.param2].name));
                    } else {
                        lj.Set("op", Json::String(l.kind == Literal::Kind::True ? "always" : "never"));
                    }
                    literals.Push(lj);
                }
                Json t = Json::Object();
                t.Set("literals", literals);
                terms.Push(t);
            }
        item.Set("terms", terms);
        item.Set("edge", Json::String(e.edge == brain::EventEdge::Rising    ? "rising"
                                      : e.edge == brain::EventEdge::Falling ? "falling"
                                                                            : "level"));
        item.Set("windowTicks", Json::Int(e.windowTicks));
        Json payload = Json::Array();
        for (uint32_t p : e.payload)
            payload.Push(Json::String(brain.params[p].name));
        item.Set("payload", payload);
        item.Set("holders", holders(e.holders));
        events.Push(item);
    }
    g.Set("events", events);
    Json loco = Json::Array();
    for (const PLocomotion &m : brain.locomotion) {
        Json item = Json::Object();
        item.Set("name", Json::String(m.name));
        item.Set("label", Json::String(m.label));
        item.Set("id", Json::String(m.id));
        item.Set("mode", Json::String(m.mode == brain::LocomotionMode::Capsule ? "capsule" : "rootMotion"));
        item.Set("move", Json::String(m.moveParam == kNone ? "" : brain.params[m.moveParam].name));
        item.Set("maxSpeed", Json::Number(m.maxSpeed));
        item.Set("maxAccel", Json::Number(m.maxAccel));
        item.Set("holders", holders(m.holders));
        loco.Push(item);
    }
    g.Set("locomotion", loco);
    const AxisMap axes = AxisMapFor(engine, brain.upAxis, brain.metersPerUnit);
    Json axisMap = Json::Object();
    Json axisList = Json::Array(), signList = Json::Array();
    for (int k = 0; k < 3; ++k) {
        axisList.Push(Json::Int(axes.axis[k]));
        signList.Push(Json::Int(axes.sign[k]));
    }
    axisMap.Set("axis", axisList);
    axisMap.Set("sign", signList);
    axisMap.Set("metreScale", Json::Number(axes.metreScale));
    axisMap.Set("positionScale", Json::Number(axes.positionScale));
    g.Set("axisMap", axisMap);
    return g;
}

std::string
Indent(int depth)
{
    return std::string(size_t(depth) * 4, ' ');
}

} // namespace brainXlate
