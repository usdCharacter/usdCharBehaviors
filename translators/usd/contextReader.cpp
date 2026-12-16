#include "translators/usd/contextReader.h"

#include "brainLoader/schemaTokens.h"
#include "translators/core/json.h"
#include "translators/usd/xlateTokens.h"

#include <pxr/base/tf/staticData.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <type_traits>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainXlate {

namespace {

TfStaticData<XlateTokensType> _xlateTokens;

} // namespace

const XlateTokensType &
XlateTokens()
{
    return *_xlateTokens;
}

namespace {

template <class T, class = void>
struct HasUpAxis : std::false_type {};
template <class T>
struct HasUpAxis<T, std::void_t<decltype(std::declval<T>().upAxis)>>
    : std::true_type {};
template <class T, class = void>
struct HasMetersPerUnit : std::false_type {};
template <class T>
struct HasMetersPerUnit<T, std::void_t<decltype(std::declval<T>().metersPerUnit)>>
    : std::true_type {};

/// The description's own metrics, when this BrainDesc carries them (a
/// later brainCompile adds upAxis and metersPerUnit).
template <class Desc>
bool
DescMetrics(const Desc &desc, std::string *upAxis, double *metersPerUnit)
{
    bool any = false;
    if constexpr (HasUpAxis<Desc>::value) {
        using T = std::decay_t<decltype(desc.upAxis)>;
        if constexpr (std::is_enum_v<T>) {
            *upAxis = static_cast<int>(desc.upAxis) == 1 ? "Z" : "Y";
            any = true;
        } else if constexpr (std::is_convertible_v<T, std::string>) {
            if (!std::string(desc.upAxis).empty()) {
                *upAxis = desc.upAxis;
                any = true;
            }
        }
    }
    if constexpr (HasMetersPerUnit<Desc>::value) {
        if (desc.metersPerUnit > 0) {
            *metersPerUnit = double(desc.metersPerUnit);
            any = true;
        }
    }
    return any;
}

std::string
ValueText(const VtValue &value)
{
    if (value.IsHolding<SdfAssetPath>())
        return value.UncheckedGet<SdfAssetPath>().GetAssetPath();
    if (value.IsHolding<std::string>())
        return value.UncheckedGet<std::string>();
    if (value.IsHolding<TfToken>())
        return value.UncheckedGet<TfToken>().GetString();
    if (value.IsHolding<bool>())
        return value.UncheckedGet<bool>() ? "true" : "false";
    if (value.IsHolding<int>())
        return std::to_string(value.UncheckedGet<int>());
    if (value.IsHolding<float>())
        return FormatNumber(value.UncheckedGet<float>());
    if (value.IsHolding<double>())
        return FormatNumber(value.UncheckedGet<double>());
    return TfStringify(value);
}

ElementInfo
InfoOf(const UsdPrim &prim)
{
    ElementInfo info;
    if (!prim)
        return info;
    info.path = prim.GetPath().GetString();
    std::string id;
    if (UsdAttribute attr = prim.GetAttribute(brainLoader::Tokens().id))
        if (attr.Get(&id))
            info.id = id;
    const XlateTokensType &x = XlateTokens();
    for (const UsdAttribute &attr : prim.GetAuthoredAttributes()) {
        const std::string &name = attr.GetName().GetString();
        for (const TfToken *prefix :
             {&x.hintGodot, &x.hintUnity, &x.hintUnreal, &x.hintOmni}) {
            if (!TfStringStartsWith(name, prefix->GetString()))
                continue;
            VtValue value;
            if (!attr.Get(&value))
                continue;
            // "brain:godot:assetPath" -> "godot:assetPath"
            info.hints[name.substr(6)] = ValueText(value);
        }
    }
    return info;
}

std::vector<ElementInfo>
Infos(const UsdStagePtr &stage, const std::vector<SdfPath> &paths)
{
    std::vector<ElementInfo> out;
    out.reserve(paths.size());
    for (const SdfPath &path : paths)
        out.push_back(InfoOf(stage->GetPrimAtPath(path.GetPrimPath())));
    for (size_t i = 0; i < paths.size(); ++i)
        out[i].path = paths[i].GetString();
    return out;
}

std::string
RelativeLabel(const SdfPath &root, const SdfPath &path)
{
    return path.MakeRelativePath(root).GetString();
}

} // namespace

void
ReadTranslateContext(const UsdStagePtr &stage, const brain::BrainDesc &desc,
                     const brainLoader::BrainPaths &paths,
                     const brainLoader::RigResolver *rig,
                     const ContextReadOptions &options,
                     TranslateContext *context,
                     std::vector<std::string> *warnings)
{
    const brainLoader::SchemaTokensType &tokens = brainLoader::Tokens();
    const XlateTokensType &x = XlateTokens();
    TranslateContext &c = *context;

    const UsdPrim root = stage->GetPrimAtPath(paths.root);
    c.root = InfoOf(root);
    c.sources = Infos(stage, paths.sources);
    c.channels = Infos(stage, paths.channels);
    c.nodes = Infos(stage, paths.nodes);
    c.machines = Infos(stage, paths.machines);
    c.states = Infos(stage, paths.states);
    c.transitions = Infos(stage, paths.transitions);
    c.outputs = Infos(stage, paths.outputs);
    c.taps = Infos(stage, paths.taps);
    c.sensors = Infos(stage, paths.sensors);
    c.goals = Infos(stage, paths.goals);
    c.slotWrites = Infos(stage, paths.slotWrites);
    // A slot is an attribute: its id is the blackboard's id and the slot
    // name, "<blackboard id>.<slot:name>".
    c.slots = Infos(stage, paths.slots);
    for (size_t i = 0; i < c.slots.size() && i < paths.slots.size(); ++i) {
        const std::string name = paths.slots[i].GetName();
        c.slots[i].id = c.slots[i].id.empty() ? std::string()
                                              : c.slots[i].id + "." + name;
        c.slots[i].hints.clear();
    }
    for (ElementInfo &info : c.slotWrites)
        info.id = info.id.empty() ? std::string() : info.id + "#write";

    // Prims the side table does not name, found by type in visit order.
    c.safeties.clear();
    c.bridges.clear();
    c.inputMaps.clear();
    c.inputContexts.clear();
    if (root) {
        std::vector<UsdPrim> maps, contexts;
        for (const UsdPrim &prim : UsdPrimRange(
                 root, UsdTraverseInstanceProxies(UsdPrimDefaultPredicate))) {
            const TfToken &type = prim.GetTypeName();
            if (type == tokens.BrainSafety)
                c.safeties.push_back(InfoOf(prim));
            else if (type == tokens.BrainHardwareBridge)
                c.bridges.push_back(InfoOf(prim));
            else if (type == tokens.BrainInputMap)
                maps.push_back(prim);
            else if (type == tokens.BrainInputContext)
                contexts.push_back(prim);
        }
        const auto channelIndex = [&](const SdfPath &path) {
            for (size_t i = 0; i < paths.channels.size(); ++i)
                if (paths.channels[i] == path)
                    return uint32_t(i);
            return brain::kNone;
        };
        for (const UsdPrim &prim : contexts) {
            InputContextInfo info;
            info.label = RelativeLabel(paths.root, prim.GetPath());
            info.info = InfoOf(prim);
            int priority = 0;
            if (UsdAttribute a = prim.GetAttribute(tokens.priority))
                a.Get(&priority);
            info.priority = priority;
            if (UsdAttribute a = prim.GetAttribute(x.consumes))
                a.Get(&info.consumes);
            if (UsdAttribute a = prim.GetAttribute(x.active))
                a.Get(&info.active);
            SdfPathVector targets;
            if (UsdRelationship rel = prim.GetRelationship(x.activeWhen))
                rel.GetTargets(&targets);
            if (!targets.empty()) {
                info.activeWhen = channelIndex(targets.front());
                if (info.activeWhen == brain::kNone && warnings)
                    warnings->push_back(prim.GetPath().GetString() +
                                        ": brain:activeWhen names no channel "
                                        "of this brain");
            }
            c.inputContexts.push_back(std::move(info));
        }
        const auto contextIndex = [&](const SdfPath &path) {
            for (size_t i = 0; i < contexts.size(); ++i)
                if (contexts[i].GetPath() == path)
                    return uint32_t(i);
            return brain::kNone;
        };
        for (const UsdPrim &prim : maps) {
            InputMapInfo map;
            map.label = RelativeLabel(paths.root, prim.GetPath());
            map.info = InfoOf(prim);
            const std::string apiPrefix = x.BrainInputBindingAPI.GetString() + ":";
            for (const TfToken &schema : prim.GetAppliedSchemas()) {
                if (!TfStringStartsWith(schema.GetString(), apiPrefix))
                    continue;
                InputBindingInfo binding;
                binding.name = schema.GetString().substr(apiPrefix.size());
                const std::string base =
                    x.bindingPrefix.GetString() + binding.name + ":";
                const auto attr = [&](const TfToken &name) {
                    return prim.GetAttribute(TfToken(base + name.GetString()));
                };
                TfToken token;
                if (UsdAttribute a = attr(x.device); a && a.Get(&token))
                    binding.device = token.GetString();
                if (UsdAttribute a = attr(x.trigger); a && a.Get(&token))
                    binding.trigger = token.GetString();
                if (UsdAttribute a = attr(x.deadzone))
                    a.Get(&binding.deadzone);
                if (UsdAttribute a = attr(x.holdTime))
                    a.Get(&binding.holdTime);
                if (UsdAttribute a = attr(x.tapTime))
                    a.Get(&binding.tapTime);
                VtTokenArray modifiers;
                if (UsdAttribute a = attr(x.modifiers); a && a.Get(&modifiers))
                    for (const TfToken &m : modifiers)
                        binding.modifiers.push_back(m.GetString());
                SdfPathVector targets;
                if (UsdRelationship rel = prim.GetRelationship(
                        TfToken(base + x.channel.GetString())))
                    rel.GetTargets(&targets);
                if (!targets.empty())
                    binding.channel = channelIndex(targets.front());
                if (binding.channel == brain::kNone && warnings)
                    warnings->push_back(prim.GetPath().GetString() + ": binding " +
                                        binding.name + " names no channel of "
                                        "this brain");
                targets.clear();
                if (UsdRelationship rel = prim.GetRelationship(
                        TfToken(base + x.context.GetString())))
                    rel.GetTargets(&targets);
                if (!targets.empty())
                    binding.context = contextIndex(targets.front());
                map.bindings.push_back(std::move(binding));
            }
            c.inputMaps.push_back(std::move(map));
        }
    }

    c.interactionPoints.clear();
    for (const UsdPrim &prim : stage->Traverse())
        if (prim.GetTypeName() == tokens.BrainInteractionPoint)
            c.interactionPoints.push_back(prim.GetPath().GetString());

    c.rigInputNames.clear();
    if (rig)
        for (const auto &input : rig->GetRigTable().inputs)
            c.rigInputNames.push_back(input.name);

    // Conventions: the stage's (UsdGeom's getters give USD's fallbacks, Y
    // and 0.01, for what it does not author); the description's when it
    // carries them, which the scene walk filled from the same stage; then
    // the overrides. "Known" means authored or overridden.
    std::string upAxis = UsdGeomGetStageUpAxis(stage).GetString();
    double metersPerUnit = UsdGeomGetStageMetersPerUnit(stage);
    bool known = stage->HasAuthoredMetadata(UsdGeomTokens->upAxis) &&
                 stage->HasAuthoredMetadata(UsdGeomTokens->metersPerUnit);
    std::string descUp = upAxis;
    double descMpu = metersPerUnit;
    if (DescMetrics(desc, &descUp, &descMpu) &&
        (descUp != upAxis || descMpu != metersPerUnit)) {
        if (warnings)
            warnings->push_back("the description's upAxis " + descUp +
                                " and metersPerUnit " + FormatNumber(descMpu) +
                                " differ from the stage's; the description's are used");
        upAxis = descUp;
        metersPerUnit = descMpu;
    }
    if (!options.upAxis.empty())
        upAxis = options.upAxis;
    if (options.metersPerUnit > 0)
        metersPerUnit = options.metersPerUnit;
    if (!options.upAxis.empty() && options.metersPerUnit > 0)
        known = true;
    c.upAxis = upAxis;
    c.metersPerUnit = metersPerUnit;
    c.stageMetricsKnown = known;
}

} // namespace brainXlate
