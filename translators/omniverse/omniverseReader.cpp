// Reads a layer the Omniverse translator wrote back into a BrainDesc and
// its context, and checks OmniGraph layers structurally. See omniverse.h.

#include "translators/omniverse/omniverse.h"

#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/stl.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>

#include <algorithm>
#include <map>
#include <set>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainXlate {

namespace {

VtDictionary
BrainData(const SdfSpecHandle &spec)
{
    const VtValue custom = spec->GetField(SdfFieldKeys->CustomData);
    if (!custom.IsHolding<VtDictionary>())
        return VtDictionary();
    const VtDictionary &dict = custom.UncheckedGet<VtDictionary>();
    const auto found = dict.find("usdBrain");
    if (found == dict.end() || !found->second.IsHolding<VtDictionary>())
        return VtDictionary();
    return found->second.UncheckedGet<VtDictionary>();
}

template <class T>
T
Get(const VtDictionary &d, const char *key, T fallback = T())
{
    const auto found = d.find(key);
    if (found == d.end() || !found->second.IsHolding<T>())
        return fallback;
    return found->second.UncheckedGet<T>();
}

std::vector<std::string>
GetStrings(const VtDictionary &d, const char *key)
{
    std::vector<std::string> out;
    for (const std::string &s : Get<VtArray<std::string>>(d, key))
        out.push_back(s);
    return out;
}

/// The element hints the writer kept in a prim's brain data ("hints").
void
ReadHints(const VtDictionary &d, std::map<std::string, std::string> *hints)
{
    if (const VtValue *value = TfMapLookupPtr(d, "hints"))
        if (value->IsHolding<VtDictionary>())
            for (const auto &hint : value->UncheckedGet<VtDictionary>())
                if (hint.second.IsHolding<std::string>())
                    (*hints)[hint.first] = hint.second.UncheckedGet<std::string>();
}

std::string
Id(const std::string &id)
{
    return id.rfind("label:", 0) == 0 ? std::string() : id;
}

std::string
TokenOf(const SdfAttributeSpecHandle &attr)
{
    if (!attr)
        return std::string();
    const VtValue v = attr->GetDefaultValue();
    if (v.IsHolding<TfToken>())
        return v.UncheckedGet<TfToken>().GetString();
    if (v.IsHolding<std::string>())
        return v.UncheckedGet<std::string>();
    return std::string();
}

brain::Value
ValueOf(const VtValue &v, brain::ValueType type)
{
    brain::Value out = brain::Value::Zero(type);
    if (v.IsHolding<bool>())
        out.i = v.UncheckedGet<bool>();
    else if (v.IsHolding<int>())
        out.i = v.UncheckedGet<int>();
    else if (v.IsHolding<float>())
        out.f[0] = v.UncheckedGet<float>();
    else if (v.IsHolding<GfVec2f>()) {
        out.f[0] = v.UncheckedGet<GfVec2f>()[0];
        out.f[1] = v.UncheckedGet<GfVec2f>()[1];
    } else if (v.IsHolding<GfVec3f>()) {
        for (int k = 0; k < 3; ++k)
            out.f[k] = v.UncheckedGet<GfVec3f>()[k];
    } else if (v.IsHolding<GfQuatf>()) {
        const GfQuatf q = v.UncheckedGet<GfQuatf>();
        out.f[0] = q.GetImaginary()[0];
        out.f[1] = q.GetImaginary()[1];
        out.f[2] = q.GetImaginary()[2];
        out.f[3] = q.GetReal();
    }
    return out;
}

brain::ValueType
TypeOf(const SdfAttributeSpecHandle &attr)
{
    const std::string t = attr->GetTypeName().GetAsToken().GetString();
    if (t == "bool")
        return brain::ValueType::Bool;
    if (t == "int")
        return brain::ValueType::Int;
    if (t == "float2")
        return brain::ValueType::Float2;
    if (t == "float3")
        return brain::ValueType::Float3;
    if (t == "quatf")
        return brain::ValueType::Quatf;
    return brain::ValueType::Float;
}

class Reader {
public:
    Reader(brain::BrainDesc &desc, TranslateContext &context)
        : d(desc), c(context)
    {
    }

    bool Read(const std::string &text, std::vector<std::string> *unknown,
              std::string *error);

private:
    uint32_t SlotByLabel(const std::string &label) const
    {
        for (uint32_t s = 0; s < d.slots.size(); ++s)
            if (d.slots[s].label == label)
                return s;
        return brain::kNone;
    }
    uint32_t OutputByLabel(const std::string &label) const
    {
        for (uint32_t o = 0; o < d.outputs.size(); ++o)
            if (d.outputs[o].label == label)
                return o;
        return brain::kNone;
    }
    /// A placeholder node that is not a comparison or boolean logic, so the
    /// analysis turns the condition into the same external parameter again.
    brain::DescRef External(const std::string &label)
    {
        brain::NodeDesc node;
        node.label = label;
        node.op = "random.chance";
        d.nodes.push_back(node);
        c.nodes.push_back({});
        return brain::DescRef::Node(uint32_t(d.nodes.size() - 1));
    }
    brain::DescRef RefOfInput(const SdfPrimSpecHandle &prim, const char *input,
                              bool wantBool);
    brain::DescRef RefOfOutput(const SdfPath &output);
    brain::DescRef GuardOfVariable(const std::string &variable);
    void Machine(const SdfPrimSpecHandle &prim, uint32_t parentState);

    brain::BrainDesc &d;
    TranslateContext &c;
    SdfLayerRefPtr _layer;
    SdfPrimSpecHandle _graph;
    std::map<std::string, std::string> _variableSlot;  // variable -> slot label
    std::set<std::string> _externalVariables;
    std::map<SdfPath, uint32_t> _nodeOf;
    std::map<std::string, SdfPrimSpecHandle> _writeOf; // variable -> write node
    struct PendingState {
        uint32_t index;
        brain::StateDesc state;
        ElementInfo info;
        std::vector<std::string> enter, update, exit;
    };
    std::vector<std::pair<uint32_t, brain::MachineDesc>> _machines;
    std::vector<std::pair<uint32_t, ElementInfo>> _machineInfo;
    std::vector<PendingState> _states;
    struct PendingTransition {
        uint32_t index;
        brain::TransitionDesc transition;
        ElementInfo info;
        SdfPath from, to;
        std::string guard, condition;
    };
    std::vector<PendingTransition> _transitions;
    std::map<SdfPath, uint32_t> _stateIndex;
    std::map<uint32_t, SdfPath> _initial;
};

brain::DescRef
Reader::RefOfOutput(const SdfPath &output)
{
    const SdfPrimSpecHandle prim = _layer->GetPrimAtPath(output.GetPrimPath());
    if (!prim)
        return brain::DescRef();
    const std::string type = TokenOf(prim->GetAttributes().get(TfToken("node:type")));
    const auto role = [&](const char *r) {
        for (const OmniNodeType &t : OmniNodeTypes())
            if (std::string(r) == t.role)
                return type == t.nodeType;
        return false;
    };
    if (role("readVariable")) {
        const std::string var = TokenOf(prim->GetAttributes().get(TfToken("inputs:variableName")));
        if (_externalVariables.count(var))
            return External(var);
        return brain::DescRef::Slot(SlotByLabel(_variableSlot[var]));
    }
    const auto known = _nodeOf.find(prim->GetPath());
    if (known != _nodeOf.end())
        return brain::DescRef::Node(known->second);
    brain::NodeDesc node;
    node.label = prim->GetName();
    if (role("compare")) {
        const std::string op = TokenOf(prim->GetAttributes().get(TfToken("inputs:operation")));
        static const std::map<std::string, std::string> ops = {
            {"<", "compare.less"}, {"<=", "compare.lessEqual"},
            {">", "compare.greater"}, {">=", "compare.greaterEqual"},
            {"==", "compare.equal"}, {"!=", "compare.notEqual"}};
        node.op = ops.count(op) ? ops.at(op) : "compare.less";
        node.inputs = {RefOfInput(prim, "inputs:a", false), RefOfInput(prim, "inputs:b", false)};
    } else if (role("not")) {
        node.op = "bool.not";
        node.inputs = {RefOfInput(prim, "inputs:value", true)};
    } else {
        node.op = role("and") ? "bool.and" : role("or") ? "bool.or" : "bool.xor";
        node.inputs = {RefOfInput(prim, "inputs:a", true), RefOfInput(prim, "inputs:b", true)};
    }
    d.nodes.push_back(node);
    c.nodes.push_back({});
    const uint32_t index = uint32_t(d.nodes.size() - 1);
    _nodeOf[prim->GetPath()] = index;
    return brain::DescRef::Node(index);
}

brain::DescRef
Reader::RefOfInput(const SdfPrimSpecHandle &prim, const char *input, bool wantBool)
{
    const SdfAttributeSpecHandle attr = prim->GetAttributes().get(TfToken(input));
    if (!attr)
        return brain::DescRef();
    const SdfPathVector sources = attr->GetConnectionPathList().GetExplicitItems();
    if (!sources.empty())
        return RefOfOutput(sources.front());
    const VtValue v = attr->GetDefaultValue();
    if (wantBool)
        return brain::DescRef::Const(brain::Value::Bool(v.IsHolding<bool>() && v.UncheckedGet<bool>()));
    return brain::DescRef::Const(brain::Value::Float(v.IsHolding<float>() ? v.UncheckedGet<float>() : 0.0f));
}

brain::DescRef
Reader::GuardOfVariable(const std::string &variable)
{
    const auto write = _writeOf.find(variable);
    if (write == _writeOf.end())
        return brain::DescRef();
    return RefOfInput(write->second, "inputs:value", true);
}

void
Reader::Machine(const SdfPrimSpecHandle &prim, uint32_t parentState)
{
    const OmniAnimGraphNames &n = OmniAnimGraphNames_();
    const VtDictionary md = BrainData(prim);
    const uint32_t m = uint32_t(Get<int>(md, "index"));
    brain::MachineDesc machine;
    machine.label = Get<std::string>(md, "label");
    machine.parentState = parentState;
    machine.maxTransitionsPerTick = uint32_t(Get<int>(md, "maxTransitionsPerTick", 1));
    if (Get<bool>(md, "entry"))
        d.entryMachine = m;
    _machines.emplace_back(m, machine);
    _machineInfo.emplace_back(m, ElementInfo{Id(Get<std::string>(md, "id")), prim->GetPath().GetString(), {}});
    if (SdfRelationshipSpecHandle rel = prim->GetRelationships().get(TfToken(n.initialState))) {
        const SdfPathVector targets = rel->GetTargetPathList().GetExplicitItems();
        if (!targets.empty())
            _initial[m] = targets.front();
    }
    for (const SdfPrimSpecHandle &state : prim->GetNameChildren()) {
        if (state->GetTypeName() != TfToken(n.stateType))
            continue;
        const VtDictionary sd = BrainData(state);
        PendingState ps;
        ps.index = uint32_t(Get<int>(sd, "index"));
        ps.state.label = Get<std::string>(sd, "label");
        ps.state.machine = m;
        ps.state.minDuration = Get<double>(sd, "minDuration");
        ps.state.resetOnEnter = Get<bool>(sd, "resetOnEnter", true);
        ps.info = {Id(Get<std::string>(sd, "id")), state->GetPath().GetString(), {}};
        ps.enter = GetStrings(sd, "onEnter");
        ps.update = GetStrings(sd, "onUpdate");
        ps.exit = GetStrings(sd, "onExit");
        _stateIndex[state->GetPath()] = ps.index;
        _states.push_back(ps);
        for (const SdfPrimSpecHandle &child : state->GetNameChildren()) {
            if (child->GetTypeName() == TfToken(n.transitionType)) {
                const VtDictionary td = BrainData(child);
                PendingTransition pt;
                pt.index = uint32_t(Get<int>(td, "index"));
                pt.transition.label = Get<std::string>(td, "label");
                pt.transition.fromAny = Get<bool>(td, "fromAny");
                pt.transition.priority = Get<int>(td, "priority");
                pt.transition.blendTime = Get<double>(td, "blendTime", 0.2);
                pt.transition.curve = brain::BlendCurve(Get<int>(td, "curve", 1));
                pt.transition.mode = brain::BlendMode(Get<int>(td, "mode"));
                pt.transition.interruptible = Get<bool>(td, "interruptible", true);
                pt.info = {Id(Get<std::string>(td, "id")), child->GetPath().GetString(), {}};
                pt.from = state->GetPath();
                if (SdfRelationshipSpecHandle rel =
                        child->GetRelationships().get(TfToken(n.transitionTarget))) {
                    const SdfPathVector targets = rel->GetTargetPathList().GetExplicitItems();
                    if (!targets.empty())
                        pt.to = targets.front();
                }
                pt.guard = Get<std::string>(td, "guard");
                pt.condition = TokenOf(child->GetAttributes().get(TfToken(n.condition)));
                _transitions.push_back(pt);
            } else if (child->GetTypeName() == TfToken(n.stateMachineType)) {
                Machine(child, ps.index);
            }
        }
    }
}

bool
Reader::Read(const std::string &text, std::vector<std::string> *unknown,
             std::string *error)
{
    _layer = SdfLayer::CreateAnonymous(".usda");
    if (!_layer->ImportFromString(text)) {
        *error = "not a USD layer";
        return false;
    }
    SdfPrimSpecHandle root;
    for (const SdfPrimSpecHandle &p : _layer->GetRootPrims())
        if (!BrainData(p).empty())
            root = p;
    if (!root) {
        *error = "no root prim with usdBrain customData: not written by brainxlate";
        return false;
    }
    const VtDictionary rd = BrainData(root);
    d = brain::BrainDesc();
    TranslateContext fresh;
    fresh.options = c.options;
    c = fresh;
    d.label = Get<std::string>(rd, "label");
    d.tickRate = Get<double>(rd, "tickRate", 60);
    d.seed = uint64_t(Get<int>(rd, "seed"));
    c.root.id = Id(Get<std::string>(rd, "id"));
    c.upAxis = Get<std::string>(rd, "upAxis", "Y");
    c.metersPerUnit = Get<double>(rd, "metersPerUnit", 1);
    c.stageMetricsKnown = Get<bool>(rd, "metricsKnown");
    ReadHints(rd, &c.root.hints);
    const std::vector<std::string> sourceIds = GetStrings(rd, "sourceIds");
    const std::vector<std::string> sources = GetStrings(rd, "sources");
    for (size_t s = 0; s < sources.size(); ++s) {
        std::vector<std::string> f;
        size_t at = 0;
        while (true) {
            const size_t bar = sources[s].find('|', at);
            f.push_back(sources[s].substr(at, bar == std::string::npos ? std::string::npos : bar - at));
            if (bar == std::string::npos)
                break;
            at = bar + 1;
        }
        if (f.size() != 6)
            continue;
        brain::SourceDesc sd;
        sd.label = f[0];
        sd.kind = brain::SourceKind(std::stoi(f[1]));
        sd.priority = std::stoi(f[2]);
        sd.arbitration = brain::Arbitration(std::stoi(f[3]));
        sd.enabled = f[4] == "1";
        sd.upstream = f[5] == "1";
        d.sources.push_back(sd);
        c.sources.push_back({s < sourceIds.size() ? Id(sourceIds[s]) : std::string(), "", {}});
    }

    for (const SdfPrimSpecHandle &p : root->GetNameChildren())
        if (p->GetTypeName() == TfToken("OmniGraph"))
            _graph = p;
    if (!_graph) {
        *error = "no OmniGraph (the Action Graph) under " + root->GetPath().GetString();
        return false;
    }

    // Variables: slots, in order, and external conditions.
    for (const SdfAttributeSpecHandle &attr : _graph->GetAttributes()) {
        const std::string name = attr->GetName();
        if (name.rfind("graph:variable:", 0) != 0)
            continue;
        const std::string var = name.substr(15);
        const VtDictionary vd = BrainData(attr);
        if (vd.empty())
            continue; // a guard variable the writer derives
        const std::string feed = Get<std::string>(vd, "feed");
        if (feed == "external") {
            _externalVariables.insert(var);
            continue;
        }
        brain::SlotDesc slot;
        slot.label = Get<std::string>(vd, "label");
        slot.type = TypeOf(attr);
        slot.initial = ValueOf(attr->GetDefaultValue(), slot.type);
        slot.merge = brain::MergeRule(Get<int>(vd, "merge"));
        d.slots.push_back(slot);
        c.slots.push_back({Id(Get<std::string>(vd, "id")), "", {}});
        _variableSlot[var] = slot.label;
    }
    d.manipHeldSlot = SlotByLabel(Get<std::string>(rd, "heldSlot"));
    for (const std::string &s : GetStrings(rd, "sensors")) {
        brain::SensorDesc sensor;
        sensor.label = s.substr(0, s.find('|'));
        sensor.resultSlot = SlotByLabel(s.substr(s.find('|') + 1));
        d.sensors.push_back(sensor);
        c.sensors.push_back({});
    }
    for (const std::string &s : GetStrings(rd, "slotWrites")) {
        brain::SlotWriteDesc write;
        write.slot = SlotByLabel(s);
        if (write.slot != brain::kNone)
            write.source = brain::DescRef::Const(brain::Value::Zero(d.slots[write.slot].type));
        d.slotWrites.push_back(write);
        c.slotWrites.push_back({});
    }

    // Nodes.
    std::set<std::string> known;
    std::map<std::string, std::string> roleOf;
    for (const OmniNodeType &t : OmniNodeTypes()) {
        known.insert(t.nodeType);
        roleOf[t.nodeType] = t.role;
    }
    std::vector<std::pair<int, SdfPrimSpecHandle>> channels, taps, outputs;
    for (const SdfPrimSpecHandle &node : _graph->GetNameChildren()) {
        if (node->GetTypeName() != TfToken("OmniGraphNode"))
            continue;
        const std::string type = TokenOf(node->GetAttributes().get(TfToken("node:type")));
        if (!known.count(type)) {
            unknown->push_back(node->GetPath().GetString());
            continue;
        }
        const std::string role = roleOf[type];
        const VtDictionary nd = BrainData(node);
        if (role == "intent" || role == "outChannel")
            channels.emplace_back(Get<int>(nd, "index"), node);
        else if (role == "tapRead")
            taps.emplace_back(Get<int>(nd, "index"), node);
        else if (role == "rigBinding" || role == "layerDrive" || role == "event" ||
                 role == "locomotion")
            outputs.emplace_back(Get<int>(nd, "index"), node);
        else if (role == "writeVariable")
            _writeOf[TokenOf(node->GetAttributes().get(TfToken("inputs:variableName")))] = node;
    }
    std::sort(channels.begin(), channels.end());
    std::sort(taps.begin(), taps.end());
    std::sort(outputs.begin(), outputs.end());
    for (const auto &[index, node] : channels) {
        const VtDictionary nd = BrainData(node);
        brain::ChannelDesc ch;
        ch.label = Get<std::string>(nd, "label");
        ch.type = brain::ValueType(Get<int>(nd, "type"));
        ch.direction = roleOf[TokenOf(node->GetAttributes().get(TfToken("node:type")))] == "intent"
                           ? brain::ChannelDirection::In
                           : brain::ChannelDirection::Out;
        ch.semantic = brain::ChannelSemantic(Get<int>(nd, "semantic"));
        ch.slot = SlotByLabel(Get<std::string>(nd, "slot"));
        ch.hasRange = Get<bool>(nd, "hasRange");
        ch.rangeMin = float(Get<double>(nd, "rangeMin"));
        ch.rangeMax = float(Get<double>(nd, "rangeMax"));
        ch.hasDefault = Get<bool>(nd, "hasDefault");
        if (ch.hasDefault) {
            const auto found = nd.find("default");
            if (found != nd.end())
                ch.defaultValue = ValueOf(found->second, ch.type);
        }
        d.channels.push_back(ch);
        c.channels.push_back({Id(Get<std::string>(nd, "id")), node->GetPath().GetString(), {}});
    }
    for (const auto &[index, node] : taps) {
        const VtDictionary nd = BrainData(node);
        brain::TapDesc tap;
        tap.label = Get<std::string>(nd, "label");
        tap.slot = SlotByLabel(Get<std::string>(nd, "slot"));
        tap.type = brain::ValueType(Get<int>(nd, "type"));
        tap.reduce = brain::TapReduce(Get<int>(nd, "reduce"));
        tap.confidence = float(Get<double>(nd, "confidence", 1));
        const int op = Get<int>(nd, "rigOpOutput", -1);
        tap.rigOpOutput = op < 0 ? brain::kNone : uint32_t(op);
        d.taps.push_back(tap);
        c.taps.push_back({Id(Get<std::string>(nd, "id")), node->GetPath().GetString(), {}});
    }
    for (const auto &[index, node] : outputs) {
        const VtDictionary nd = BrainData(node);
        brain::OutputDesc out;
        out.label = Get<std::string>(nd, "label");
        out.kind = brain::OutputKind(Get<int>(nd, "kind"));
        const std::string rig = Get<std::string>(nd, "rigInput");
        if (!rig.empty()) {
            auto it = std::find(c.rigInputNames.begin(), c.rigInputNames.end(), rig);
            if (it == c.rigInputNames.end())
                it = c.rigInputNames.insert(c.rigInputNames.end(), rig);
            out.rigInput = uint32_t(it - c.rigInputNames.begin());
        }
        out.hostKind = uint8_t(Get<int>(nd, "hostKind"));
        out.targetKind = brain::TargetKind(Get<int>(nd, "targetKind"));
        out.space = brain::Space(Get<int>(nd, "space"));
        out.smoothing = Get<double>(nd, "smoothing");
        out.holdOnExit = Get<bool>(nd, "holdOnExit");
        out.value = Get<double>(nd, "value", 1);
        out.fadeTime = Get<double>(nd, "fadeTime");
        out.rangeMin = Get<double>(nd, "rangeMin");
        out.rangeMax = Get<double>(nd, "rangeMax", 1);
        if (Get<bool>(nd, "hasClip"))
            out.clipTimeInput = 0;
        out.edge = brain::EventEdge(Get<int>(nd, "edge"));
        out.window = Get<double>(nd, "window");
        for (const std::string &s : GetStrings(nd, "payload"))
            out.payloadSlots.push_back(SlotByLabel(s));
        out.mode = brain::LocomotionMode(Get<int>(nd, "mode"));
        out.maxSpeed = Get<double>(nd, "maxSpeed", 5);
        out.maxAccel = Get<double>(nd, "maxAccel", 10);
        out.turnRate = Get<double>(nd, "turnRate", 540);
        const std::string source = Get<std::string>(nd, "source");
        if (!source.empty())
            out.source = brain::DescRef::Slot(SlotByLabel(source));
        const std::string move = Get<std::string>(nd, "move");
        if (!move.empty())
            out.move = brain::DescRef::Slot(SlotByLabel(move));
        if (out.kind == brain::OutputKind::Event)
            out.trigger = RefOfInput(node, "inputs:trigger", true);
        d.outputs.push_back(out);
        c.outputs.push_back({Id(Get<std::string>(nd, "id")), node->GetPath().GetString(), {}});
        ReadHints(nd, &c.outputs.back().hints);
    }
    d.rigInputCount = uint32_t(c.rigInputNames.size());

    // The Animation Graph.
    const OmniAnimGraphNames &n = OmniAnimGraphNames_();
    for (const SdfPrimSpecHandle &p : root->GetNameChildren())
        if (p->GetTypeName() == TfToken(n.graphType))
            for (const SdfPrimSpecHandle &m : p->GetNameChildren())
                if (m->GetTypeName() == TfToken(n.stateMachineType))
                    Machine(m, brain::kNone);
    std::sort(_machines.begin(), _machines.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    std::sort(_machineInfo.begin(), _machineInfo.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    std::sort(_states.begin(), _states.end(),
              [](const PendingState &a, const PendingState &b) { return a.index < b.index; });
    std::sort(_transitions.begin(), _transitions.end(),
              [](const PendingTransition &a, const PendingTransition &b) {
                  return a.index < b.index;
              });
    for (auto &[m, machine] : _machines) {
        if (_initial.count(m) && _stateIndex.count(_initial[m]))
            machine.initialState = _stateIndex[_initial[m]];
        d.machines.push_back(machine);
    }
    for (auto &[m, info] : _machineInfo)
        c.machines.push_back(info);
    for (PendingState &ps : _states) {
        for (const std::string &l : ps.enter)
            ps.state.onEnter.push_back(OutputByLabel(l));
        for (const std::string &l : ps.update)
            ps.state.onUpdate.push_back(OutputByLabel(l));
        for (const std::string &l : ps.exit)
            ps.state.onExit.push_back(OutputByLabel(l));
        d.states.push_back(ps.state);
        c.states.push_back(ps.info);
    }
    for (PendingTransition &pt : _transitions) {
        pt.transition.from = _stateIndex.count(pt.from) ? _stateIndex[pt.from] : brain::kNone;
        pt.transition.to = _stateIndex.count(pt.to) ? _stateIndex[pt.to] : brain::kNone;
        if (pt.guard == "slot")
            pt.transition.guard = brain::DescRef::Slot(SlotByLabel(_variableSlot[pt.condition]));
        else if (pt.guard == "node" || pt.guard == "const")
            pt.transition.guard = GuardOfVariable(pt.condition);
        else if (pt.guard == "external")
            pt.transition.guard = External(pt.condition);
        d.transitions.push_back(pt.transition);
        c.transitions.push_back(pt.info);
    }
    if (d.entryMachine == brain::kNone && !d.machines.empty())
        d.entryMachine = 0;
    return true;
}

} // namespace

bool
ReadOmniLayer(const std::string &text, brain::BrainDesc *desc,
              TranslateContext *context, std::vector<std::string> *unknownNodes,
              std::string *error)
{
    Reader reader(*desc, *context);
    return reader.Read(text, unknownNodes, error);
}

std::vector<std::string>
CheckOmniLayer(const std::string &text)
{
    std::vector<std::string> problems;
    SdfLayerRefPtr layer = SdfLayer::CreateAnonymous(".usda");
    if (!layer->ImportFromString(text))
        return {"not a USD layer"};
    std::vector<SdfPrimSpecHandle> stack;
    for (const SdfPrimSpecHandle &p : layer->GetRootPrims())
        stack.push_back(p);
    while (!stack.empty()) {
        const SdfPrimSpecHandle p = stack.back();
        stack.pop_back();
        for (const SdfPrimSpecHandle &child : p->GetNameChildren())
            stack.push_back(child);
        const std::string where = p->GetPath().GetString();
        if (p->GetTypeName() == TfToken("OmniGraph")) {
            if (TokenOf(p->GetAttributes().get(TfToken("evaluator:type"))).empty())
                problems.push_back(where + ": OmniGraph without evaluator:type");
            SdfAttributeSpecHandle version = p->GetAttributes().get(TfToken("fileFormatVersion"));
            if (!version || !version->GetDefaultValue().IsHolding<GfVec2i>())
                problems.push_back(where + ": OmniGraph without an int2 fileFormatVersion");
        }
        if (p->GetTypeName() == TfToken("OmniGraphNode")) {
            if (TokenOf(p->GetAttributes().get(TfToken("node:type"))).empty())
                problems.push_back(where + ": OmniGraphNode without node:type");
            SdfAttributeSpecHandle version = p->GetAttributes().get(TfToken("node:typeVersion"));
            if (!version || !version->GetDefaultValue().IsHolding<int>())
                problems.push_back(where + ": OmniGraphNode without an int node:typeVersion");
            const SdfPrimSpecHandle parent = layer->GetPrimAtPath(p->GetPath().GetParentPath());
            if (!parent || parent->GetTypeName() != TfToken("OmniGraph"))
                problems.push_back(where + ": OmniGraphNode outside an OmniGraph");
        }
        for (const SdfAttributeSpecHandle &attr : p->GetAttributes())
            for (const SdfPath &target : attr->GetConnectionPathList().GetExplicitItems()) {
                const SdfPrimSpecHandle owner = layer->GetPrimAtPath(target.GetPrimPath());
                if (!owner || !owner->GetAttributes().get(target.GetNameToken()))
                    problems.push_back(attr->GetPath().GetString() + " connects to " +
                                       target.GetString() + ", which the layer does not have");
            }
    }
    return problems;
}

} // namespace brainXlate
