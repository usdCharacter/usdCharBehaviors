// The Omniverse translator: an Action Graph and an Animation Graph in one
// USD layer. See omniverse.h and translators/README.md, "Omniverse".

#include "translators/omniverse/omniverse.h"

#include "translators/core/rigLimit.h"
#include "translators/core/targets.h"

#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/sdf/variantSetSpec.h>

#include <algorithm>
#include <map>
#include <set>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainXlate {

const OmniAnimGraphNames &
OmniAnimGraphNames_()
{
    // PROVISIONAL. Not verified against a Kit file (the spec's
    // "Verification status": Animation Graph prim types and variable
    // layouts are not published). The state machine names follow the ACE
    // Animation Graph guide's vocabulary by name only.
    static const OmniAnimGraphNames names = {
        "AnimationGraph",             // graphType
        "AnimationGraphStateMachine", // stateMachineType
        "AnimationGraphState",        // stateType
        "AnimationGraphTransition",   // transitionType
        "initialState",               // initialState
        "target",                     // transitionTarget
        "inputs:condition",           // condition
        "inputs:duration",            // duration
        "skelRoot",                   // skelRoot
    };
    return names;
}

const std::vector<OmniNodeType> &
OmniNodeTypes()
{
    // The layout (node:type, node:typeVersion, inputs:/outputs:, .connect)
    // is verified; the type names are OmniGraph's node library as
    // remembered, not checked against a Kit build: verified = false.
    static const std::vector<OmniNodeType> types = {
        {"onTick", "omni.graph.action.OnTick", 1, false},
        {"sequence", "omni.graph.action.Sequence", 1, false},
        {"readVariable", "omni.graph.core.ReadVariable", 2, false},
        {"writeVariable", "omni.graph.core.WriteVariable", 2, false},
        {"compare", "omni.graph.nodes.Compare", 1, false},
        {"and", "omni.graph.nodes.BooleanAnd", 1, false},
        {"or", "omni.graph.nodes.BooleanOr", 1, false},
        {"xor", "omni.graph.nodes.BooleanXor", 1, false},
        {"not", "omni.graph.nodes.BooleanNot", 1, false},
        {"fixedStep", "usdBrain.FixedStepAccumulator", 1, true},
        {"intent", "usdBrain.Intent", 1, true},
        {"outChannel", "usdBrain.OutChannel", 1, true},
        {"tapRead", "usdBrain.TapRead", 1, true},
        {"rigBinding", "usdBrain.RigBinding", 1, true},
        {"layerDrive", "usdBrain.LayerDrive", 1, true},
        {"event", "usdBrain.Event", 1, true},
        {"locomotion", "usdBrain.Locomotion", 1, true},
    };
    return types;
}

namespace {

const char kEngine[] = "omniverse";
// The hint namespace of BrainOmniAPI: brain:omni:assetPath.
const char kHints[] = "omni";

/// The omni: hints of an element, for the brain data of its prim.
VtDictionary
OmniHints(const std::map<std::string, std::string> &hints)
{
    VtDictionary out;
    for (const auto &hint : hints)
        if (hint.first.rfind(std::string(kHints) + ":", 0) == 0)
            out[hint.first] = hint.second;
    return out;
}

const OmniNodeType &
NodeType(const char *role)
{
    for (const OmniNodeType &t : OmniNodeTypes())
        if (std::string(role) == t.role)
            return t;
    return OmniNodeTypes().front();
}

SdfValueTypeName
SdfType(brain::ValueType type)
{
    switch (type) {
    case brain::ValueType::Bool:
    case brain::ValueType::Event: return SdfValueTypeNames->Bool;
    case brain::ValueType::Int: return SdfValueTypeNames->Int;
    case brain::ValueType::Float: return SdfValueTypeNames->Float;
    case brain::ValueType::Float2: return SdfValueTypeNames->Float2;
    case brain::ValueType::Float3: return SdfValueTypeNames->Float3;
    case brain::ValueType::Quatf: return SdfValueTypeNames->Quatf;
    }
    return SdfValueTypeNames->Float;
}

VtValue
SdfValue(const brain::Value &v)
{
    switch (v.type) {
    case brain::ValueType::Bool:
    case brain::ValueType::Event: return VtValue(v.i != 0);
    case brain::ValueType::Int: return VtValue(int(v.i));
    case brain::ValueType::Float: return VtValue(v.f[0]);
    case brain::ValueType::Float2: return VtValue(GfVec2f(v.f[0], v.f[1]));
    case brain::ValueType::Float3: return VtValue(GfVec3f(v.f[0], v.f[1], v.f[2]));
    case brain::ValueType::Quatf:
        return VtValue(GfQuatf(v.f[3], v.f[0], v.f[1], v.f[2]));
    }
    return VtValue();
}

/// Makes \p list hold exactly \p path, written as `= <path>`.
template <class Proxy>
void
SetExplicit(Proxy list, const SdfPath &path)
{
    list.ClearEditsAndMakeExplicit();
    list.GetExplicitItems().push_back(path);
}

class Writer {
public:
    Writer(const brain::BrainDesc &desc, const TranslateContext &context,
           const PortableBrain &brain, TranslateReport &report)
        : d(desc), c(context), b(brain), r(report)
    {
    }

    std::string Write(const std::string &existing);

private:
    /// What a person authored in the previous layer on prims this writer
    /// writes again, which the rewrite would lose: composition arcs and
    /// variant sets of a prim (the graph prim, say), attribute metadata,
    /// and connections from a kept unknown node into a written node.
    void _KeepAuthored(const SdfLayerRefPtr &old, const std::vector<SdfPath> &kept);

public:

private:
    SdfPrimSpecHandle Prim(const SdfPrimSpecHandle &parent, const std::string &name,
                           const std::string &type)
    {
        return SdfPrimSpec::New(parent, Identifier(name), SdfSpecifierDef, type);
    }
    SdfAttributeSpecHandle Attr(const SdfPrimSpecHandle &prim, const std::string &name,
                                const SdfValueTypeName &type, const VtValue &value,
                                bool uniform = false, bool custom = true)
    {
        SdfAttributeSpecHandle attr = SdfAttributeSpec::New(
            prim, name, type, uniform ? SdfVariabilityUniform : SdfVariabilityVarying,
            custom);
        if (!value.IsEmpty())
            attr->SetDefaultValue(value);
        return attr;
    }
    void Connect(const SdfPrimSpecHandle &prim, const std::string &name,
                 const SdfValueTypeName &type, const SdfPath &target)
    {
        SdfAttributeSpecHandle attr = prim->GetAttributes().get(TfToken(name));
        if (!attr)
            attr = Attr(prim, name, type, VtValue());
        SetExplicit(attr->GetConnectionPathList(), target);
    }
    void Data(const SdfSpecHandle &spec, const VtDictionary &data)
    {
        VtDictionary custom;
        custom["usdBrain"] = data;
        spec->SetField(SdfFieldKeys->CustomData, VtValue(custom));
    }
    SdfPrimSpecHandle Node(const std::string &name, const char *role)
    {
        const OmniNodeType &t = NodeType(role);
        SdfPrimSpecHandle node = Prim(_graph, name, "OmniGraphNode");
        // As OmniGraph writes them: plain (not custom), varying.
        Attr(node, "node:type", SdfValueTypeNames->Token, VtValue(TfToken(t.nodeType)), false, false);
        Attr(node, "node:typeVersion", SdfValueTypeNames->Int, VtValue(t.typeVersion), false, false);
        return node;
    }
    /// Chains \p node after the previous writer node on the execution path.
    void Exec(const SdfPrimSpecHandle &node)
    {
        Connect(node, "inputs:execIn", SdfValueTypeNames->UInt, _execOut);
        Attr(node, "outputs:execOut", SdfValueTypeNames->UInt, VtValue());
        _execOut = node->GetPath().AppendProperty(TfToken("outputs:execOut"));
    }
    SdfPath ReadVar(uint32_t param);
    /// The output attribute that computes \p e, or an empty path with
    /// \p constant set for a constant.
    SdfPath EmitExpr(const Expr &e, const std::string &prefix, int *counter,
                     VtValue *constant);
    void Operand(const SdfPrimSpecHandle &node, const char *input, const Expr &e,
                 const std::string &prefix, int *counter, bool asBool);
    std::string SlotLabel(uint32_t slot) const
    {
        return slot < d.slots.size() ? d.slots[slot].label : std::string();
    }
    std::string ParamOfSlot(uint32_t slot) const
    {
        for (const Param &p : b.params)
            if (p.slot == slot)
                return p.name;
        return std::string();
    }
    VtArray<std::string> OutputLabels(const std::vector<uint32_t> &outputs) const
    {
        VtArray<std::string> out;
        for (uint32_t o : outputs)
            out.push_back(d.outputs[o].label);
        return out;
    }
    std::string Id(const std::vector<ElementInfo> &infos, uint32_t i) const
    {
        return i < infos.size() ? infos[i].id : std::string();
    }
    void Machine(const SdfPrimSpecHandle &parent, uint32_t m);

    const brain::BrainDesc &d;
    const TranslateContext &c;
    const PortableBrain &b;
    TranslateReport &r;
    SdfLayerRefPtr _layer;
    SdfPrimSpecHandle _graph;
    SdfPath _execOut;
    std::map<uint32_t, SdfPath> _reads;
    std::map<uint32_t, std::string> _guardVar; // desc transition -> variable
};

SdfPath
Writer::ReadVar(uint32_t param)
{
    const auto found = _reads.find(param);
    if (found != _reads.end())
        return found->second;
    SdfPrimSpecHandle node = Node("read_" + b.params[param].name, "readVariable");
    Attr(node, "inputs:variableName", SdfValueTypeNames->Token,
         VtValue(TfToken(b.params[param].name)), true);
    Attr(node, "outputs:value", SdfType(b.params[param].type), VtValue());
    const SdfPath out = node->GetPath().AppendProperty(TfToken("outputs:value"));
    _reads[param] = out;
    return out;
}

void
Writer::Operand(const SdfPrimSpecHandle &node, const char *input, const Expr &e,
                const std::string &prefix, int *counter, bool asBool)
{
    VtValue constant;
    const SdfPath source = EmitExpr(e, prefix, counter, &constant);
    const SdfValueTypeName type = asBool ? SdfValueTypeNames->Bool
                                         : SdfValueTypeNames->Float;
    if (source.IsEmpty())
        Attr(node, input, type, constant);
    else
        Connect(node, input, type, source);
}

SdfPath
Writer::EmitExpr(const Expr &e, const std::string &prefix, int *counter,
                 VtValue *constant)
{
    using K = Expr::Kind;
    switch (e.kind) {
    case K::True: *constant = VtValue(true); return SdfPath();
    case K::False: *constant = VtValue(false); return SdfPath();
    case K::Number: *constant = VtValue(e.number); return SdfPath();
    case K::Param: return ReadVar(e.param);
    default: break;
    }
    const char *role = e.kind == K::Cmp   ? "compare"
                       : e.kind == K::And ? "and"
                       : e.kind == K::Or  ? "or"
                       : e.kind == K::Xor ? "xor"
                                          : "not";
    const std::string name = prefix + "_" + std::to_string((*counter)++);
    SdfPrimSpecHandle node = Node(name, role);
    if (e.kind == K::Cmp) {
        Operand(node, "inputs:a", e.args[0], prefix, counter, false);
        Operand(node, "inputs:b", e.args[1], prefix, counter, false);
        Attr(node, "inputs:operation", SdfValueTypeNames->Token,
             VtValue(TfToken(CmpOpSymbol(e.op))), true);
    } else if (e.kind == K::Not) {
        Operand(node, "inputs:value", e.args[0], prefix, counter, true);
    } else {
        Operand(node, "inputs:a", e.args[0], prefix, counter, true);
        Operand(node, "inputs:b", e.args[1], prefix, counter, true);
    }
    Attr(node, "outputs:result", SdfValueTypeNames->Bool, VtValue());
    return node->GetPath().AppendProperty(TfToken("outputs:result"));
}

void
Writer::Machine(const SdfPrimSpecHandle &parent, uint32_t m)
{
    const OmniAnimGraphNames &n = OmniAnimGraphNames_();
    const brain::MachineDesc &md = d.machines[m];
    SdfPrimSpecHandle machine = Prim(parent, LabelTail(md.label, 1), n.stateMachineType);
    VtDictionary data;
    data["provisional"] = true;
    data["index"] = int(m);
    data["id"] = Id(c.machines, m);
    data["label"] = md.label;
    data["maxTransitionsPerTick"] = int(md.maxTransitionsPerTick);
    data["entry"] = m == d.entryMachine;
    Data(machine, data);
    std::map<uint32_t, SdfPrimSpecHandle> statePrims;
    for (uint32_t s = 0; s < d.states.size(); ++s) {
        const brain::StateDesc &st = d.states[s];
        if (st.machine != m)
            continue;
        SdfPrimSpecHandle state = Prim(machine, LabelTail(st.label, 1), n.stateType);
        VtDictionary sd;
        sd["index"] = int(s);
        sd["id"] = Id(c.states, s);
        sd["label"] = st.label;
        sd["minDuration"] = st.minDuration;
        sd["resetOnEnter"] = st.resetOnEnter;
        sd["onEnter"] = OutputLabels(st.onEnter);
        sd["onUpdate"] = OutputLabels(st.onUpdate);
        sd["onExit"] = OutputLabels(st.onExit);
        Data(state, sd);
        statePrims[s] = state;
    }
    if (md.initialState != brain::kNone && statePrims.count(md.initialState)) {
        SdfRelationshipSpecHandle rel =
            SdfRelationshipSpec::New(machine, n.initialState, true);
        SetExplicit(rel->GetTargetPathList(), statePrims[md.initialState]->GetPath());
    }
    for (const auto &[s, state] : statePrims) {
        for (uint32_t t = 0; t < d.transitions.size(); ++t) {
            const brain::TransitionDesc &tr = d.transitions[t];
            if (tr.from != s)
                continue;
            SdfPrimSpecHandle prim = Prim(state, LabelTail(tr.label, 1), n.transitionType);
            if (statePrims.count(tr.to)) {
                SdfRelationshipSpecHandle rel =
                    SdfRelationshipSpec::New(prim, n.transitionTarget, true);
                SetExplicit(rel->GetTargetPathList(), statePrims[tr.to]->GetPath());
            }
            std::string condition;
            std::string guardKind = "none";
            if (tr.guard.kind == brain::DescRef::Kind::Slot) {
                condition = ParamOfSlot(tr.guard.index);
                guardKind = "slot";
            } else if (_guardVar.count(t)) {
                condition = _guardVar[t];
                guardKind = tr.guard.kind == brain::DescRef::Kind::Const ? "const" : "node";
            }
            for (const FlatTransition &ft : b.machine.transitions)
                if (ft.desc == t && ft.externalGuard) {
                    condition = b.params[ft.guardParam].name;
                    guardKind = "external";
                }
            Attr(prim, n.condition, SdfValueTypeNames->Token, VtValue(TfToken(condition)), true);
            Attr(prim, n.duration, SdfValueTypeNames->Float,
                 VtValue(float(tr.mode == brain::BlendMode::Crossfade ? tr.blendTime : 0)), true);
            VtDictionary td;
            td["index"] = int(t);
            td["id"] = Id(c.transitions, t);
            td["label"] = tr.label;
            td["fromAny"] = tr.fromAny;
            td["priority"] = int(tr.priority);
            td["blendTime"] = tr.blendTime;
            td["curve"] = int(tr.curve);
            td["mode"] = int(tr.mode);
            td["interruptible"] = tr.interruptible;
            td["guard"] = guardKind;
            Data(prim, td);
        }
    }
    for (uint32_t child = 0; child < d.machines.size(); ++child)
        if (d.machines[child].parentState != brain::kNone &&
            statePrims.count(d.machines[child].parentState))
            Machine(statePrims[d.machines[child].parentState], child);
}

std::string
Writer::Write(const std::string &existing)
{
    _layer = SdfLayer::CreateAnonymous(".usda");
    const std::string rootName = Identifier(b.name);
    _layer->SetDefaultPrim(TfToken(rootName));
    _layer->SetField(SdfPath::AbsoluteRootPath(), TfToken("upAxis"),
                     VtValue(TfToken(b.upAxis)));
    _layer->SetField(SdfPath::AbsoluteRootPath(), TfToken("metersPerUnit"),
                     VtValue(b.metersPerUnit));
    VtDictionary layerData;
    VtDictionary info;
    info["exporter"] = std::string("brainxlate omniverse");
    info["exportVersion"] = 1;
    info["animationGraphProvisional"] = std::string(
        "Animation Graph prim types and attribute names are not verified "
        "against a Kit file; see translators/README.md");
    layerData["usdBrain"] = info;
    _layer->SetCustomLayerData(layerData);

    SdfPrimSpecHandle root = SdfPrimSpec::New(_layer, rootName, SdfSpecifierDef, "Xform");
    VtDictionary rd;
    rd["id"] = c.root.id;
    rd["label"] = d.label;
    rd["tickRate"] = d.tickRate;
    rd["seed"] = int(d.seed);
    rd["upAxis"] = b.upAxis;
    rd["metersPerUnit"] = b.metersPerUnit;
    rd["metricsKnown"] = c.stageMetricsKnown;
    // The root's own hints (brain:omni:assetPath names this layer), so a
    // layer read back writes itself to the same path.
    if (!c.root.hints.empty())
        if (const VtDictionary hints = OmniHints(c.root.hints); !hints.empty())
            rd["hints"] = hints;
    VtArray<std::string> sources, sourceIds;
    for (uint32_t s = 0; s < d.sources.size(); ++s) {
        const brain::SourceDesc &sd = d.sources[s];
        sources.push_back(sd.label + "|" + std::to_string(int(sd.kind)) + "|" +
                          std::to_string(sd.priority) + "|" +
                          std::to_string(int(sd.arbitration)) + "|" +
                          (sd.enabled ? "1" : "0") + "|" + (sd.upstream ? "1" : "0"));
        sourceIds.push_back(Id(c.sources, s));
    }
    rd["sources"] = sources;
    rd["sourceIds"] = sourceIds;
    VtArray<std::string> sensors, writes;
    for (const brain::SensorDesc &s : d.sensors)
        sensors.push_back(s.label + "|" + SlotLabel(s.resultSlot));
    for (const brain::SlotWriteDesc &w : d.slotWrites)
        writes.push_back(SlotLabel(w.slot));
    rd["sensors"] = sensors;
    rd["slotWrites"] = writes;
    rd["heldSlot"] = SlotLabel(d.manipHeldSlot);
    Data(root, rd);

    // --- the Action Graph ------------------------------------------------------
    _graph = Prim(root, "ActionGraph", "OmniGraph");
    Attr(_graph, "evaluator:type", SdfValueTypeNames->Token, VtValue(TfToken("execution")), false, false);
    Attr(_graph, "evaluationMode", SdfValueTypeNames->Token, VtValue(TfToken("Automatic")), false, false);
    Attr(_graph, "fabricCacheBacking", SdfValueTypeNames->Token, VtValue(TfToken("Shared")), false, false);
    Attr(_graph, "fileFormatVersion", SdfValueTypeNames->Int2, VtValue(GfVec2i(1, 9)), false, false);
    Attr(_graph, "pipelineStage", SdfValueTypeNames->Token,
         VtValue(TfToken("pipelineStageSimulation")), false, false);
    VtDictionary gd;
    gd["writeTiming"] = std::string(
        "brain: every slot write lands at the end of the tick; Action Graph: a "
        "write node takes effect when it executes (carried only)");
    gd["variablesProvisional"] = true;
    Data(_graph, gd);

    // Variables: one per blackboard slot and external condition.
    for (const Param &p : b.params) {
        SdfAttributeSpecHandle var = Attr(_graph, "graph:variable:" + p.name,
                                          SdfType(p.type), SdfValue(p.initial));
        VtDictionary vd;
        vd["id"] = p.id;
        vd["label"] = p.label;
        vd["feed"] = std::string(ParamFeedName(p.feed));
        vd["merge"] = p.slot < d.slots.size() ? int(d.slots[p.slot].merge) : 0;
        vd["slotMetadata"] = std::string("tick stamp and confidence carried only");
        Data(var, vd);
    }

    SdfPrimSpecHandle tick = Node("on_tick", "onTick");
    Attr(tick, "outputs:tick", SdfValueTypeNames->UInt, VtValue());
    Attr(tick, "outputs:deltaSeconds", SdfValueTypeNames->Double, VtValue());
    SdfPrimSpecHandle step = Node("fixed_step", "fixedStep");
    Connect(step, "inputs:execIn", SdfValueTypeNames->UInt,
            tick->GetPath().AppendProperty(TfToken("outputs:tick")));
    Connect(step, "inputs:deltaSeconds", SdfValueTypeNames->Double,
            tick->GetPath().AppendProperty(TfToken("outputs:deltaSeconds")));
    Attr(step, "inputs:step", SdfValueTypeNames->Double, VtValue(1.0 / d.tickRate));
    Attr(step, "outputs:tick", SdfValueTypeNames->UInt, VtValue());
    VtDictionary sd;
    sd["role"] = std::string("fires outputs:tick once per whole brain tick of "
                             "accumulated deltaSeconds");
    Data(step, sd);
    _execOut = step->GetPath().AppendProperty(TfToken("outputs:tick"));

    // Intents and out channels.
    for (uint32_t ch = 0; ch < d.channels.size(); ++ch) {
        const brain::ChannelDesc &cd = d.channels[ch];
        const bool in = cd.direction == brain::ChannelDirection::In;
        SdfPrimSpecHandle node = Node((in ? "intent_" : "publish_") + cd.label,
                                      in ? "intent" : "outChannel");
        VtDictionary nd;
        nd["index"] = int(ch);
        nd["id"] = Id(c.channels, ch);
        nd["label"] = cd.label;
        nd["type"] = int(cd.type);
        nd["semantic"] = int(cd.semantic);
        nd["slot"] = SlotLabel(cd.slot);
        nd["hasRange"] = cd.hasRange;
        nd["rangeMin"] = double(cd.rangeMin);
        nd["rangeMax"] = double(cd.rangeMax);
        nd["hasDefault"] = cd.hasDefault;
        if (cd.hasDefault)
            nd["default"] = SdfValue(cd.defaultValue);
        Data(node, nd);
        const std::string param = ParamOfSlot(cd.slot);
        if (param.empty())
            continue;
        uint32_t index = 0;
        while (index < b.params.size() && b.params[index].name != param)
            ++index;
        if (!in) {
            Connect(node, "inputs:value", SdfType(cd.type == brain::ValueType::Event
                                                      ? brain::ValueType::Bool
                                                      : cd.type),
                    ReadVar(index));
            continue;
        }
        Attr(node, "outputs:value", SdfType(cd.type), VtValue());
        SdfPrimSpecHandle write = Node("write_" + param, "writeVariable");
        Attr(write, "inputs:variableName", SdfValueTypeNames->Token, VtValue(TfToken(param)), true);
        Connect(write, "inputs:value", SdfType(cd.type),
                node->GetPath().AppendProperty(TfToken("outputs:value")));
        Exec(write);
    }

    // Taps: brain-only nodes.
    for (uint32_t t = 0; t < d.taps.size(); ++t) {
        const brain::TapDesc &tap = d.taps[t];
        SdfPrimSpecHandle node = Node("tap_" + tap.label, "tapRead");
        VtDictionary nd;
        nd["index"] = int(t);
        nd["id"] = Id(c.taps, t);
        nd["label"] = tap.label;
        nd["slot"] = SlotLabel(tap.slot);
        nd["type"] = int(tap.type);
        nd["reduce"] = int(tap.reduce);
        nd["confidence"] = double(tap.confidence);
        nd["rigOpOutput"] = int(tap.rigOpOutput == brain::kNone ? -1 : int(tap.rigOpOutput));
        Data(node, nd);
    }

    // Guards: compare and boolean nodes, one variable per condition.
    std::set<uint32_t> done;
    for (const FlatTransition &ft : b.machine.transitions) {
        if (!done.insert(ft.desc).second || ft.externalGuard)
            continue;
        const brain::TransitionDesc &tr = d.transitions[ft.desc];
        if (tr.guard.kind == brain::DescRef::Kind::None ||
            tr.guard.kind == brain::DescRef::Kind::Slot)
            continue;
        const std::string name = "guard_" + Identifier(LabelTail(tr.label, 2));
        Attr(_graph, "graph:variable:" + name, SdfValueTypeNames->Bool, VtValue(false));
        _guardVar[ft.desc] = name;
        int counter = 0;
        VtValue constant;
        const SdfPath source = EmitExpr(ft.guard, "g_" + Identifier(LabelTail(tr.label, 2)),
                                        &counter, &constant);
        SdfPrimSpecHandle write = Node("write_" + name, "writeVariable");
        Attr(write, "inputs:variableName", SdfValueTypeNames->Token, VtValue(TfToken(name)), true);
        if (source.IsEmpty())
            Attr(write, "inputs:value", SdfValueTypeNames->Bool, constant);
        else
            Connect(write, "inputs:value", SdfValueTypeNames->Bool, source);
        Exec(write);
    }

    // Outputs: brain-only nodes carrying the brain's data.
    for (uint32_t o = 0; o < d.outputs.size(); ++o) {
        const brain::OutputDesc &out = d.outputs[o];
        static const char *const roles[4] = {"rigBinding", "layerDrive", "event", "locomotion"};
        static const char *const prefixes[4] = {"rig_", "layer_", "event_", "loco_"};
        const int k = int(out.kind) & 3;
        SdfPrimSpecHandle node = Node(prefixes[k] + out.label, roles[k]);
        VtDictionary nd;
        nd["index"] = int(o);
        nd["id"] = Id(c.outputs, o);
        nd["label"] = out.label;
        nd["kind"] = int(out.kind);
        nd["rigInput"] = out.rigInput < c.rigInputNames.size()
                             ? c.rigInputNames[out.rigInput]
                             : std::string();
        nd["hostKind"] = int(out.hostKind);
        nd["targetKind"] = int(out.targetKind);
        nd["space"] = int(out.space);
        nd["smoothing"] = out.smoothing;
        nd["holdOnExit"] = out.holdOnExit;
        nd["value"] = out.value;
        nd["fadeTime"] = out.fadeTime;
        nd["rangeMin"] = out.rangeMin;
        nd["rangeMax"] = out.rangeMax;
        nd["hasClip"] = out.clipTimeInput != brain::kNone;
        nd["edge"] = int(out.edge);
        nd["window"] = out.window;
        VtArray<std::string> payload;
        for (uint32_t s : out.payloadSlots)
            payload.push_back(SlotLabel(s));
        nd["payload"] = payload;
        nd["mode"] = int(out.mode);
        nd["maxSpeed"] = out.maxSpeed;
        nd["maxAccel"] = out.maxAccel;
        nd["turnRate"] = out.turnRate;
        nd["source"] = out.source.kind == brain::DescRef::Kind::Slot
                           ? SlotLabel(out.source.index)
                           : std::string();
        nd["move"] = out.move.kind == brain::DescRef::Kind::Slot ? SlotLabel(out.move.index)
                                                                : std::string();
        bool maps = true;
        for (const std::string &line : r.runPathRequired)
            if (line.find("'" + out.label + "'") != std::string::npos)
                maps = false;
        nd["runPathRequired"] = !maps;
        // The output's hints decided the mapping: kept so a layer read back
        // maps it the same way.
        if (o < c.outputs.size())
            if (const VtDictionary hints = OmniHints(c.outputs[o].hints); !hints.empty())
                nd["hints"] = hints;
        if (out.kind == brain::OutputKind::RigBinding && out.targetKind == brain::TargetKind::IkGoal)
            nd["ikTarget"] = std::string("ControlRigAPI controlRig:IKTargets");
        Data(node, nd);
        if (out.kind == brain::OutputKind::Event) {
            const char *input = "inputs:trigger";
            for (const PEvent &e : b.events) {
                if (e.output != o)
                    continue;
                if (e.externalTrigger) {
                    Connect(node, input, SdfValueTypeNames->Bool, ReadVar(e.triggerParam));
                } else {
                    int counter = 0;
                    VtValue constant;
                    const SdfPath source =
                        EmitExpr(e.trigger, "e_" + Identifier(out.label), &counter, &constant);
                    if (source.IsEmpty())
                        Attr(node, input, SdfValueTypeNames->Bool, constant);
                    else
                        Connect(node, input, SdfValueTypeNames->Bool, source);
                }
            }
        } else {
            const brain::DescRef &ref =
                out.kind == brain::OutputKind::Locomotion ? out.move : out.source;
            if (ref.kind == brain::DescRef::Kind::Slot) {
                const std::string param = ParamOfSlot(ref.index);
                for (uint32_t i = 0; i < b.params.size(); ++i)
                    if (b.params[i].name == param)
                        Connect(node, "inputs:value", SdfType(b.params[i].type), ReadVar(i));
            }
        }
    }

    // --- the Animation Graph (provisional names) --------------------------------
    const OmniAnimGraphNames &n = OmniAnimGraphNames_();
    SdfPrimSpecHandle anim = Prim(root, "AnimationGraph", n.graphType);
    SdfRelationshipSpec::New(anim, n.skelRoot, true);
    VtDictionary ad;
    ad["provisional"] = true;
    ad["note"] = std::string("prim types and attribute names from "
                             "translators/omniverse OmniAnimGraphNames, not verified");
    Data(anim, ad);
    for (uint32_t m = 0; m < d.machines.size(); ++m)
        if (d.machines[m].parentState == brain::kNone)
            Machine(anim, m);

    // --- nodes of the previous layer this writer does not know ---------------
    if (!existing.empty()) {
        SdfLayerRefPtr old = SdfLayer::CreateAnonymous(".usda");
        if (old->ImportFromString(existing)) {
            std::set<std::string> known;
            for (const OmniNodeType &t : OmniNodeTypes())
                known.insert(t.nodeType);
            std::vector<SdfPrimSpecHandle> stack;
            for (const SdfPrimSpecHandle &p : old->GetRootPrims())
                stack.push_back(p);
            std::vector<SdfPath> keep;
            while (!stack.empty()) {
                SdfPrimSpecHandle p = stack.back();
                stack.pop_back();
                for (const SdfPrimSpecHandle &child : p->GetNameChildren())
                    stack.push_back(child);
                if (p->GetTypeName() != TfToken("OmniGraphNode"))
                    continue;
                SdfAttributeSpecHandle type = p->GetAttributes().get(TfToken("node:type"));
                if (!type)
                    continue;
                const std::string name = type->GetDefaultValue().IsHolding<TfToken>()
                                             ? type->GetDefaultValue().UncheckedGet<TfToken>().GetString()
                                             : std::string();
                if (!known.count(name))
                    keep.push_back(p->GetPath());
            }
            std::sort(keep.begin(), keep.end());
            for (const SdfPath &path : keep) {
                if (_layer->GetPrimAtPath(path))
                    continue;
                if (!_layer->GetPrimAtPath(path.GetParentPath()))
                    SdfCreatePrimInLayer(_layer, path.GetParentPath());
                SdfCopySpec(old, path, _layer, path);
                r.notes.push_back("kept the OmniGraph node " + path.GetString() +
                                  " of the previous export untouched (node:type "
                                  "not written by this translator)");
            }
            _KeepAuthored(old, keep);
        }
    }

    std::string text;
    _layer->ExportToString(&text);
    return text;
}

void
Writer::_KeepAuthored(const SdfLayerRefPtr &old, const std::vector<SdfPath> &kept)
{
    const auto fromKept = [&](const SdfPath &target) {
        for (const SdfPath &k : kept)
            if (target.HasPrefix(k))
                return true;
        return false;
    };
    static const TfToken arcs[] = {
        SdfFieldKeys->References, SdfFieldKeys->Payload,
        SdfFieldKeys->InheritPaths, SdfFieldKeys->Specializes,
        SdfFieldKeys->VariantSetNames, SdfFieldKeys->VariantSelection};
    static const TfToken attrInfo[] = {
        SdfFieldKeys->CustomData, SdfFieldKeys->Documentation,
        SdfFieldKeys->DisplayName, SdfFieldKeys->DisplayGroup,
        SdfFieldKeys->Hidden};
    std::vector<SdfPrimSpecHandle> stack;
    for (const SdfPrimSpecHandle &p : old->GetRootPrims())
        stack.push_back(p);
    while (!stack.empty()) {
        const SdfPrimSpecHandle p = stack.back();
        stack.pop_back();
        for (const SdfPrimSpecHandle &child : p->GetNameChildren())
            stack.push_back(child);
        const SdfPath path = p->GetPath();
        if (fromKept(path))
            continue; // copied whole
        const SdfPrimSpecHandle now = _layer->GetPrimAtPath(path);
        if (!now)
            continue;
        for (const TfToken &field : arcs) {
            VtValue value;
            if (old->HasField(path, field, &value) && !_layer->HasField(path, field)) {
                _layer->SetField(path, field, value);
                r.notes.push_back("kept " + field.GetString() + " of " +
                                  path.GetString() + " from the previous export");
            }
        }
        for (const auto &entry : p->GetVariantSets()) {
            const SdfPath setPath = path.AppendVariantSelection(entry.first, "");
            if (!_layer->GetObjectAtPath(setPath))
                SdfCopySpec(old, setPath, _layer, setPath);
        }
        for (const SdfAttributeSpecHandle &attr : p->GetAttributes()) {
            const SdfPath attrPath = attr->GetPath();
            SdfAttributeSpecHandle mine = _layer->GetAttributeAtPath(attrPath);
            // A connection from a kept node into a written node.
            std::vector<SdfPath> foreign;
            for (const SdfPath &target : attr->GetConnectionPathList().GetAddedOrExplicitItems())
                if (fromKept(target))
                    foreign.push_back(target);
            if (!mine) {
                if (!foreign.empty()) {
                    SdfCopySpec(old, attrPath, _layer, attrPath);
                    r.notes.push_back("kept " + attrPath.GetString() +
                                      " and its connection from a kept node");
                }
                continue;
            }
            for (const TfToken &field : attrInfo) {
                VtValue value;
                if (old->HasField(attrPath, field, &value) &&
                    !_layer->HasField(attrPath, field))
                    _layer->SetField(attrPath, field, value);
            }
            if (foreign.empty())
                continue;
            if (mine->GetConnectionPathList().HasKeys()) {
                r.notes.push_back("replaced the connection of " +
                                  attrPath.GetString() + " from " +
                                  foreign.front().GetString() +
                                  ": the brain writes that input");
                continue;
            }
            mine->GetConnectionPathList().ClearEditsAndMakeExplicit();
            for (const SdfPath &target : foreign)
                mine->GetConnectionPathList().GetExplicitItems().push_back(target);
            r.notes.push_back("kept the connection of " + attrPath.GetString() +
                              " from the kept node " + foreign.front().GetString());
        }
    }
}

class OmniverseTranslator : public BrainTranslator {
public:
    const char *Target() const override { return kEngine; }

    std::vector<ElementKind> SupportedKinds() const override
    {
        return {ElementKind::Root,       ElementKind::Source,   ElementKind::Channel,
                ElementKind::Slot,       ElementKind::Node,     ElementKind::Machine,
                ElementKind::State,      ElementKind::Transition, ElementKind::LayerDrive,
                ElementKind::Event,      ElementKind::Locomotion, ElementKind::RigBinding,
                ElementKind::Tap};
    }

    bool Translate(const brain::BrainDesc &desc, const TranslateContext &context,
                   TranslateResult *result) const override
    {
        *result = TranslateResult();
        TranslateReport &report = result->report;
        TargetTraits traits;
        traits.engine = kEngine;
        traits.rig = &OmniRigCapabilities();
        PortableBrain brain;
        if (!BuildPortable(desc, context, traits, &brain, &report))
            return FinishTranslate(context, kEngine, {}, result);
        // Taps ride along as brain-only nodes: carried, not dropped.
        std::vector<ReportEntry> dropped;
        for (ReportEntry &e : report.dropped) {
            if (e.kind == ElementKind::Tap) {
                e.what = "carried: a usdBrain.TapRead node (extra data Kit keeps "
                         "and ignores)";
                e.why = "Action Graph reads a prim attribute or joint "
                        "transform instead (divergence row 7); the brain-only "
                        "node needs the optional Kit extension to run";
                report.lossy.push_back(e);
            } else {
                dropped.push_back(e);
            }
        }
        report.dropped = std::move(dropped);
        // Action Graph has no input mapping: the input profile does not
        // translate; intents are usdBrain.Intent nodes the host writes.
        std::vector<ReportEntry> translated;
        for (ReportEntry &e : report.translated) {
            if (e.kind != ElementKind::InputMap) {
                translated.push_back(e);
                continue;
            }
            e.what = "not translated";
            e.why = "Action Graph has no input mapping; the host writes the "
                    "usdBrain.Intent nodes";
            report.dropped.push_back(e);
        }
        report.translated = std::move(translated);
        for (uint32_t i = 0; i < context.inputContexts.size(); ++i)
            report.dropped.push_back(
                {ElementKind::InputContext, i, context.inputContexts[i].label,
                 context.inputContexts[i].info.id, "not translated",
                 "Action Graph has no input mapping contexts",
                 PortableRule::Input});

        const std::string stem = AssetStem(desc, context, kHints);
        const std::string path = stem + ".usda";
        const auto existing = context.existingAssets.find(path);
        Writer writer(desc, context, brain, report);
        Asset asset;
        asset.path = path;
        asset.role = "Action Graph and Animation Graph layer";
        asset.bytes = writer.Write(existing == context.existingAssets.end()
                                       ? std::string()
                                       : existing->second);
        result->assets.push_back(std::move(asset));

        for (const OmniNodeType &t : OmniNodeTypes())
            if (!t.verified)
                report.unverified.push_back("Omniverse: node:type '" +
                                            std::string(t.nodeType) + "' (" + t.role +
                                            "), typeVersion " +
                                            std::to_string(t.typeVersion));
        const OmniAnimGraphNames &n = OmniAnimGraphNames_();
        report.unverified.push_back(
            std::string("Omniverse: PROVISIONAL Animation Graph prim types ") +
            n.graphType + ", " + n.stateMachineType + ", " + n.stateType + ", " +
            n.transitionType + " and attributes " + n.initialState + ", " +
            n.transitionTarget + ", " + n.condition + ", " + n.duration + ", " +
            n.skelRoot + " (the spec: not published; confirm from a Kit file)");
        report.unverified.push_back(
            "Omniverse: graph variables as graph:variable:<name> attributes of "
            "the OmniGraph prim (the spec: variable layouts unverified)");
        report.unverified.push_back(
            "Omniverse: the graph's evaluationMode, fabricCacheBacking, "
            "pipelineStage values and fileFormatVersion (1, 9)");
        report.lossy.push_back(
            {ElementKind::Root, 0, desc.label, context.root.id, "write timing",
             "the brain lands every slot write at the end of the tick; an Action "
             "Graph write takes effect when its node executes. Carried as "
             "customData (divergence row 6)",
             PortableRule::Target});
        report.lossy.push_back(
            {ElementKind::Root, 0, desc.label, context.root.id, "execution",
             "the fixed tick becomes an on-tick node and a usdBrain fixed-step "
             "accumulator node (divergence row 4); the accumulator needs the "
             "optional Kit extension that registers the brain node types",
             PortableRule::Target});
        report.notes.push_back(
            "verified here structurally only: no Kit; the layer round-trips "
            "through this translator's reader (write, read, write gives the "
            "same bytes)");

        std::vector<ManifestEntry> entries;
        ModelManifestEntries(brain, path, &entries);
        return FinishTranslate(context, kEngine, std::move(entries), result);
    }
};

} // namespace

std::unique_ptr<BrainTranslator>
MakeOmniverseTranslator()
{
    return std::make_unique<OmniverseTranslator>();
}

} // namespace brainXlate
