#include "brainCompile/compile.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainOps/ops.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <queue>
#include <utility>

namespace brain {
namespace {

std::string
Named(const char *kind, const std::string &label, size_t index)
{
    if (label.empty())
        return std::string(kind) + " #" + std::to_string(index);
    return std::string(kind) + " '" + label + "'";
}

bool
TypeOk(ValueType t)
{
    return uint8_t(t) < kValueTypeCount;
}

/// \p v with the components its type does not use zeroed and a Bool or
/// Event stored as 0 or 1, so equal values are bitwise equal.
Value
Canonical(const Value &v)
{
    Value c;
    c.type = v.type;
    const int n = ValueTypeFloatCount(v.type);
    if (n > 0) {
        for (int k = 0; k < n; ++k)
            c.f[k] = v.f[k];
    } else if (v.type == ValueType::Int) {
        c.i = v.i;
    } else {
        c.i = v.i != 0;
    }
    return c;
}

class Compiler {
public:
    explicit Compiler(const BrainDesc &desc) : d(desc) {}

    bool Run(Program *program, std::vector<Diagnostic> *diagnostics)
    {
        if (!Limits()) {
            if (diagnostics)
                diagnostics->insert(diagnostics->end(), diags.begin(), diags.end());
            return false;
        }
        Header();
        Slots();
        Sources();
        Channels();
        ResolveOps();
        OrderNodes();
        BuildOps();
        SlotWrites();
        Machines();
        States();
        MachineLinks();
        Transitions();
        Outputs();
        Taps();
        Sensors();
        Goals();
        Manip();
        SlotWriters();
        if (!failed) {
            std::string why;
            if (!ValidateProgram(p, &why))
                Error("internal", "the compiled program failed validation: " + why);
            // Brain::Create takes exactly the sum of the ops' state words.
            uint64_t stateWords = 0;
            for (const OpInfo *op : nodeOps)
                stateWords += op ? op->stateWords : 0;
            if (stateWords != p.opStateWords)
                Error("internal",
                      "the compiled program has " + std::to_string(p.opStateWords) +
                      " op state words but its ops use " +
                      std::to_string(stateWords));
        }
        if (!failed)
            Warnings();
        if (diagnostics)
            diagnostics->insert(diagnostics->end(), diags.begin(), diags.end());
        if (failed)
            return false;
        if (program)
            *program = std::move(p);
        return true;
    }

private:
    const BrainDesc &d;
    Program p;
    std::vector<Diagnostic> diags;
    bool failed = false;
    bool tickRateOk = false;

    std::vector<const OpInfo *> nodeOps;  // per authored node, null if unknown
    std::vector<uint32_t> nodeFirstWire;  // per authored node
    std::vector<uint32_t> nodeFirstState; // per authored node
    std::vector<uint32_t> order;          // authored node indices, run order
    std::vector<std::vector<std::string>> slotWriters;
    std::vector<uint8_t> slotRead;
    std::vector<uint8_t> outputNamed;
    /// Per output, for a RigBinding whose source resolved: its value type.
    std::vector<uint8_t> bindingTyped;
    std::vector<ValueType> bindingType;
    std::vector<uint8_t> transitionOk;

    void Error(const char *code, const std::string &message)
    {
        diags.push_back({Diagnostic::Severity::Error, code, message});
        failed = true;
    }
    void Warn(const char *code, const std::string &message)
    {
        diags.push_back({Diagnostic::Severity::Warning, code, message});
    }

    std::string SlotName(size_t i) const { return Named("slot", d.slots[i].label, i); }
    std::string NodeName(size_t i) const { return Named("node", d.nodes[i].label, i); }
    std::string MachineName(size_t i) const { return Named("machine", d.machines[i].label, i); }
    std::string StateName(size_t i) const { return Named("state", d.states[i].label, i); }
    std::string OutputName(size_t i) const { return Named("output", d.outputs[i].label, i); }

    template <class E>
    void Enum(E value, E last, const std::string &owner, const char *what)
    {
        if (uint8_t(value) > uint8_t(last))
            Error("bad-value", owner + " has an unknown " + what + " (" +
                               std::to_string(unsigned(uint8_t(value))) + ")");
    }

    /// Authored seconds as ticks: round-to-nearest of seconds * tickRate.
    /// A positive duration shorter than half a tick therefore becomes 0
    /// ticks (at 60 Hz, anything under 1/120 s); it is not raised to 1.
    /// Negative and non-finite times are errors.
    uint32_t Ticks(double seconds, const std::string &owner, const char *what)
    {
        if (!std::isfinite(seconds) || seconds < 0) {
            Error("bad-value", owner + " " + what + " is " +
                               std::to_string(seconds) +
                               " s; it must be finite and not negative");
            return 0;
        }
        if (!tickRateOk)
            return 0;
        const double ticks = std::round(seconds * d.tickRate);
        if (ticks > 4294967294.0) {
            Error("bad-value", owner + " " + what + " is too long (" +
                               std::to_string(seconds) + " s)");
            return 0;
        }
        return uint32_t(ticks);
    }

    float Narrow(double v, const std::string &owner, const char *what,
                 bool allowNegative)
    {
        if (!std::isfinite(v) || std::fabs(v) > double(FLT_MAX) ||
            (!allowNegative && v < 0)) {
            Error("bad-value", owner + " " + what + " is " + std::to_string(v) +
                               (allowNegative ? "; it must be finite"
                                              : "; it must be finite and not negative"));
            return 0;
        }
        return float(v);
    }

    /// Resolves \p r into \p out and its type. False for Kind::None and
    /// for a ref that cannot be resolved; the second has been reported,
    /// or points at a node whose op is unknown, which has.
    bool Resolve(const DescRef &r, const std::string &owner, const char *what,
                 Ref *out, ValueType *type, std::string *from)
    {
        *out = Ref();
        switch (r.kind) {
        case DescRef::Kind::None:
            return false;
        case DescRef::Kind::Const:
            if (!TypeOk(r.constant.type)) {
                Error("bad-value", std::string(what) + " of " + owner +
                                   " is a constant of an unknown type");
                return false;
            }
            out->kind = RefKind::Const;
            out->constant = Canonical(r.constant);
            *type = r.constant.type;
            *from = "a constant";
            return true;
        case DescRef::Kind::Slot:
            if (r.index >= d.slots.size()) {
                Error("bad-index", std::string(what) + " of " + owner +
                                   " names slot " + std::to_string(r.index) +
                                   ", outside the " +
                                   std::to_string(d.slots.size()) + " slots");
                return false;
            }
            slotRead[r.index] = 1;
            out->kind = RefKind::Slot;
            out->index = r.index;
            *type = d.slots[r.index].type;
            *from = SlotName(r.index);
            return true;
        case DescRef::Kind::NodeOutput: {
            if (r.index >= d.nodes.size()) {
                Error("bad-index", std::string(what) + " of " + owner +
                                   " names node " + std::to_string(r.index) +
                                   ", outside the " +
                                   std::to_string(d.nodes.size()) + " nodes");
                return false;
            }
            const OpInfo *op = nodeOps[r.index];
            if (!op)
                return false;
            if (r.output >= op->outputCount) {
                Error("bad-index", std::string(what) + " of " + owner +
                                   " names output " + std::to_string(r.output) +
                                   " of " + NodeName(r.index) + ", but op '" +
                                   op->name + "' has " +
                                   std::to_string(unsigned(op->outputCount)));
                return false;
            }
            out->kind = RefKind::Wire;
            out->index = nodeFirstWire[r.index] + r.output;
            *type = op->outputTypes[r.output];
            *from = NodeName(r.index) + " output '" +
                    (op->outputNames[r.output] ? op->outputNames[r.output] : "?") +
                    "'";
            return true;
        }
        }
        Error("bad-value", std::string(what) + " of " + owner +
                           " has an unknown ref kind");
        return false;
    }

    /// Resolves \p r and checks its type is one of \p allowed (any type
    /// when empty). A missing ref is an error when \p required. \p type,
    /// when given, receives the type; the return of that is in \p known.
    Ref Want(const DescRef &r, const std::string &owner, const char *what,
             bool required, std::initializer_list<ValueType> allowed,
             ValueType *type = nullptr, bool *known = nullptr)
    {
        if (known)
            *known = false;
        if (r.kind == DescRef::Kind::None) {
            if (required)
                Error("bad-value", owner + " has no " + what);
            return Ref();
        }
        Ref out;
        ValueType t = ValueType::Float;
        std::string from;
        if (!Resolve(r, owner, what, &out, &t, &from))
            return Ref();
        if (allowed.size() &&
            std::find(allowed.begin(), allowed.end(), t) == allowed.end()) {
            std::string want;
            for (ValueType a : allowed) {
                if (!want.empty())
                    want += " or ";
                want += ValueTypeName(a);
            }
            Error("type-mismatch", std::string(what) + " of " + owner + " is " +
                                   ValueTypeName(t) + " (" + from +
                                   "), expected " + want);
            return Ref();
        }
        if (type)
            *type = t;
        if (known)
            *known = true;
        return out;
    }

    /// The table limits of program.h, before any table is walked. A node
    /// has at most kOpMaxOutputs wires, so the wire table is checked once
    /// the ops are resolved.
    bool Limits()
    {
        const struct {
            size_t count;
            uint32_t limit;
            const char *table;
        } tables[] = {
            {d.slots.size(), kMaxSlots, "slot"},
            {d.sources.size(), kMaxSources, "source"},
            {d.channels.size(), kMaxChannels, "channel"},
            {d.nodes.size(), kMaxOps, "node"},
            {d.slotWrites.size(), kMaxSlotWrites, "slot write"},
            {d.machines.size(), kMaxMachines, "machine"},
            {d.states.size(), kMaxStates, "state"},
            {d.transitions.size(), kMaxTransitions, "transition"},
            {d.outputs.size(), kMaxOutputs, "output"},
            {d.taps.size(), kMaxTaps, "tap"},
            {d.sensors.size(), kMaxSensors, "sensor"},
            {d.goals.size(), kMaxGoals, "goal"},
        };
        for (const auto &t : tables)
            if (t.count > t.limit)
                Error("bad-value",
                      std::string("the brain has ") + std::to_string(t.count) +
                      " entries in its " + t.table + " table; the limit is " +
                      std::to_string(t.limit));
        return !failed;
    }

    void Header()
    {
        if (d.formatVersion != kBrainFormatVersion)
            Error("format-version",
                  "the brain asks for format version " +
                  std::to_string(d.formatVersion) +
                  "; this compiler writes " + std::to_string(kBrainFormatVersion));
        tickRateOk = std::isfinite(d.tickRate) && d.tickRate > 0 &&
                     d.tickRate <= 1000;
        if (!tickRateOk)
            Error("tick-rate", "tick rate " + std::to_string(d.tickRate) +
                               " Hz is not in (0, 1000]");
        p.formatVersion = kBrainFormatVersion;
        p.tickRate = d.tickRate;
        p.seed = d.seed;
        p.rig = d.rig;
        p.entryMachine = d.entryMachine;
        p.manipReleaseBlendTicks =
            Ticks(d.manipReleaseBlend, "the brain", "manip release blend");
    }

    void Slots()
    {
        slotWriters.resize(d.slots.size());
        slotRead.assign(d.slots.size(), 0);
        p.slots.resize(d.slots.size());
        for (size_t i = 0; i < d.slots.size(); ++i) {
            const SlotDesc &s = d.slots[i];
            SlotDef &def = p.slots[i];
            def.label = s.label;
            def.type = s.type;
            def.merge = s.merge;
            if (!TypeOk(s.type)) {
                Error("bad-value", SlotName(i) + " has an unknown type");
                continue;
            }
            Enum(s.merge, MergeRule::Sum, SlotName(i), "merge rule");
            // SlotDesc has no "has initial" flag: a default-constructed
            // initial (float 0) on a slot of another type means unauthored.
            if (s.initial.type == s.type)
                def.initial = Canonical(s.initial);
            else if (s.initial == Value())
                def.initial = Value::Zero(s.type);
            else
                Error("type-mismatch",
                      SlotName(i) + " is " + ValueTypeName(s.type) +
                      " but its initial value is " +
                      ValueTypeName(s.initial.type));
            const ValueType t = s.type;
            bool mergeOk = true;
            switch (s.merge) {
            case MergeRule::Max:
                mergeOk = t == ValueType::Float || t == ValueType::Int;
                break;
            case MergeRule::Or:
                mergeOk = t == ValueType::Bool;
                break;
            case MergeRule::Sum:
                mergeOk = t == ValueType::Float || t == ValueType::Float2 ||
                          t == ValueType::Float3 || t == ValueType::Int;
                break;
            default:
                break;
            }
            if (!mergeOk) {
                static const char *const rules[] = {"none", "max", "or", "sum"};
                Error("type-mismatch",
                      SlotName(i) + " is " + ValueTypeName(t) +
                      ", which merge rule '" + rules[uint8_t(s.merge)] +
                      "' cannot combine");
            }
        }
    }

    void Sources()
    {
        p.sources.resize(d.sources.size());
        for (size_t i = 0; i < d.sources.size(); ++i) {
            const SourceDesc &s = d.sources[i];
            SourceDef &def = p.sources[i];
            const std::string owner = Named("source", s.label, i);
            Enum(s.kind, SourceKind::Script, owner, "kind");
            Enum(s.arbitration, Arbitration::Max, owner, "arbitration");
            def.kind = s.kind;
            def.priority = s.priority;
            def.arbitration = s.arbitration;
            def.enabled = s.enabled;
            def.upstream = s.upstream;
            def.label = s.label;
        }
    }

    void Channels()
    {
        p.channels.resize(d.channels.size());
        for (size_t i = 0; i < d.channels.size(); ++i) {
            const ChannelDesc &c = d.channels[i];
            ChannelDef &def = p.channels[i];
            const std::string owner = Named("channel", c.label, i);
            def.type = c.type;
            def.direction = c.direction;
            def.semantic = c.semantic;
            def.slot = c.slot;
            def.label = c.label;
            Enum(c.direction, ChannelDirection::Out, owner, "direction");
            Enum(c.semantic, ChannelSemantic::Action, owner, "semantic");
            const bool typeOk = TypeOk(c.type);
            if (!typeOk)
                Error("bad-value", owner + " has an unknown type");
            if (c.slot >= d.slots.size()) {
                Error("bad-index", owner + " names slot " + std::to_string(c.slot) +
                                   ", outside the " +
                                   std::to_string(d.slots.size()) + " slots");
            } else {
                const ValueType st = d.slots[c.slot].type;
                // An event channel may fill a bool slot as well as an event one.
                const bool match = st == c.type ||
                    (c.type == ValueType::Event && st == ValueType::Bool);
                if (typeOk && TypeOk(st) && !match)
                    Error("type-mismatch",
                          owner + " is " + ValueTypeName(c.type) + " but its " +
                          SlotName(c.slot) + " is " + ValueTypeName(st));
                if (c.direction == ChannelDirection::In)
                    slotWriters[c.slot].push_back(owner);
                else
                    slotRead[c.slot] = 1;
            }
            if (!typeOk)
                continue;
            if (!c.hasDefault)
                def.defaultValue = Value::Zero(c.type);
            else if (c.defaultValue.type == c.type)
                def.defaultValue = Canonical(c.defaultValue);
            else
                Error("type-mismatch",
                      owner + " is " + ValueTypeName(c.type) +
                      " but its default is " +
                      ValueTypeName(c.defaultValue.type));
            if (c.hasRange) {
                const bool floatType = c.type == ValueType::Float ||
                                       c.type == ValueType::Float2 ||
                                       c.type == ValueType::Float3;
                if (!floatType)
                    Error("type-mismatch",
                          owner + " is " + ValueTypeName(c.type) +
                          " and cannot have a range; only float, float2 and "
                          "float3 channels are clamped");
                else if (!std::isfinite(c.rangeMin) || !std::isfinite(c.rangeMax) ||
                         !(c.rangeMin <= c.rangeMax))
                    Error("bad-value",
                          owner + " range [" + std::to_string(c.rangeMin) + ", " +
                          std::to_string(c.rangeMax) + "] is not ordered and finite");
                def.hasRange = true;
                def.rangeMin = c.rangeMin;
                def.rangeMax = c.rangeMax;
            }
        }
    }

    void ResolveOps()
    {
        nodeOps.assign(d.nodes.size(), nullptr);
        for (size_t i = 0; i < d.nodes.size(); ++i) {
            const NodeDesc &n = d.nodes[i];
            const OpInfo *op = FindOp(n.op);
            if (!op) {
                Error("unknown-op", NodeName(i) + " names op '" + n.op +
                                    "', which the op registry does not hold");
                continue;
            }
            if (n.opVersion == 0 || n.opVersion > op->version) {
                Error("unknown-op",
                      NodeName(i) + " asks for version " +
                      std::to_string(n.opVersion) + " of op '" + n.op +
                      "'; the registry holds version " +
                      std::to_string(op->version) +
                      (n.opVersion == 0 ? " and versions start at 1" : ""));
                continue;
            }
            if (n.opVersion < op->version) {
                // The runtime binds an op only at the registered version.
                Error("unknown-op",
                      NodeName(i) + " was authored for version " +
                      std::to_string(n.opVersion) + " of op '" + n.op +
                      "'; the registry has version " +
                      std::to_string(op->version) +
                      ", and op upgrades are not supported yet");
                continue;
            }
            nodeOps[i] = op;
        }
    }

    /// Fills `order` (Kahn, always taking the lowest authored index that
    /// is ready) and the wire and state offsets that follow from it.
    /// A node depends on the producers of its NodeOutput inputs, except
    /// producers that break cycles: their outputs are published before any
    /// op runs. A breaksCycle op itself still waits for its own producers,
    /// so its kernel stores this tick's value.
    void OrderNodes()
    {
        const size_t n = d.nodes.size();
        order.clear();
        order.reserve(n);
        bool allKnown = true;
        for (const OpInfo *op : nodeOps)
            allKnown = allKnown && op;
        if (allKnown) {
            std::vector<std::vector<uint32_t>> deps(n), users(n);
            std::vector<uint32_t> pending(n, 0);
            for (size_t i = 0; i < n; ++i) {
                const NodeDesc &node = d.nodes[i];
                const size_t count =
                    std::min<size_t>(node.inputs.size(), nodeOps[i]->inputCount);
                for (size_t k = 0; k < count; ++k) {
                    const DescRef &r = node.inputs[k];
                    if (r.kind != DescRef::Kind::NodeOutput || r.index >= n ||
                        nodeOps[r.index]->breaksCycle)
                        continue;
                    deps[i].push_back(r.index);
                    users[r.index].push_back(uint32_t(i));
                    ++pending[i];
                }
            }
            std::priority_queue<uint32_t, std::vector<uint32_t>,
                                std::greater<uint32_t>> ready;
            for (size_t i = 0; i < n; ++i)
                if (pending[i] == 0)
                    ready.push(uint32_t(i));
            std::vector<uint8_t> done(n, 0);
            while (!ready.empty()) {
                const uint32_t i = ready.top();
                ready.pop();
                done[i] = 1;
                order.push_back(i);
                for (uint32_t u : users[i])
                    if (--pending[u] == 0)
                        ready.push(u);
            }
            if (order.size() < n)
                ReportCycles(deps, done);
            for (size_t i = 0; i < n; ++i)
                if (!done[i])
                    order.push_back(uint32_t(i));
        } else {
            for (size_t i = 0; i < n; ++i)
                order.push_back(uint32_t(i));
        }

        nodeFirstWire.assign(n, 0);
        nodeFirstState.assign(n, 0);
        p.wires.clear();
        p.opStateWords = 0;
        for (uint32_t i : order) {
            nodeFirstWire[i] = uint32_t(p.wires.size());
            nodeFirstState[i] = p.opStateWords;
            const OpInfo *op = nodeOps[i];
            if (!op)
                continue;
            for (int k = 0; k < op->outputCount; ++k)
                p.wires.push_back(op->outputTypes[k]);
            p.opStateWords += op->stateWords;
        }
        if (p.wires.size() > kMaxWires)
            Error("bad-value",
                  "the brain has " + std::to_string(p.wires.size()) +
                  " entries in its wire table; the limit is " +
                  std::to_string(kMaxWires));
    }

    /// Every node Kahn left behind has a dependency that was also left
    /// behind, so walking "lowest-index unfinished producer" from any of
    /// them runs into a cycle. Each cycle found is reported once.
    void ReportCycles(const std::vector<std::vector<uint32_t>> &deps,
                      const std::vector<uint8_t> &done)
    {
        const size_t n = deps.size();
        std::vector<uint32_t> mark(n, 0);
        uint32_t walk = 0;
        for (size_t start = 0; start < n; ++start) {
            if (done[start] || mark[start])
                continue;
            ++walk;
            std::vector<uint32_t> path;
            uint32_t cur = uint32_t(start);
            while (!mark[cur]) {
                mark[cur] = walk;
                path.push_back(cur);
                uint32_t next = kNone;
                for (uint32_t dep : deps[cur])
                    if (!done[dep] && dep < next)
                        next = dep;
                if (next == kNone)
                    break; // cannot happen; see above
                cur = next;
            }
            if (mark[cur] != walk)
                continue; // ran into a cycle already reported
            auto first = std::find(path.begin(), path.end(), cur);
            if (first == path.end())
                continue;
            // The walk went consumer to producer; report in data-flow
            // order starting at the lowest authored index.
            std::vector<uint32_t> cycle(first, path.end());
            std::reverse(cycle.begin(), cycle.end());
            std::rotate(cycle.begin(),
                        std::min_element(cycle.begin(), cycle.end()), cycle.end());
            std::string text;
            for (uint32_t node : cycle)
                text += NodeName(node) + " -> ";
            text += NodeName(cycle.front());
            Error("cycle", "connection cycle with no cycle-breaking (delay) op "
                           "on it: " + text);
        }
    }

    void BuildOps()
    {
        const size_t n = d.nodes.size();
        std::vector<OpDef> built(n);
        for (size_t i = 0; i < n; ++i) {
            const NodeDesc &node = d.nodes[i];
            const OpInfo *op = nodeOps[i];
            OpDef &def = built[i];
            def.label = node.label;
            def.opVersion = node.opVersion;
            def.firstWire = nodeFirstWire[i];
            def.firstState = nodeFirstState[i];
            if (!op)
                continue;
            if (node.inputs.size() > op->inputCount)
                Error("bad-index",
                      NodeName(i) + " authors " +
                      std::to_string(node.inputs.size()) + " inputs but op '" +
                      op->name + "' takes " +
                      std::to_string(unsigned(op->inputCount)));
            def.inputs.resize(op->inputCount);
            for (size_t k = 0; k < op->inputCount; ++k) {
                Ref &ref = def.inputs[k];
                const std::string what =
                    std::string("input '") +
                    (op->inputNames[k] ? op->inputNames[k] : "?") + "'";
                if (k >= node.inputs.size() ||
                    node.inputs[k].kind == DescRef::Kind::None) {
                    ref.kind = RefKind::Const;
                    ref.constant = Canonical(op->inputDefaults[k]);
                    continue;
                }
                ref = Want(node.inputs[k], NodeName(i), what.c_str(), false,
                           {op->inputTypes[k]});
            }
        }
        p.opNames.clear();
        p.ops.clear();
        p.ops.reserve(n);
        for (uint32_t i : order) {
            OpDef &def = built[i];
            if (nodeOps[i]) {
                const std::string name = nodeOps[i]->name;
                auto it = std::find(p.opNames.begin(), p.opNames.end(), name);
                def.opName = uint32_t(it - p.opNames.begin());
                if (it == p.opNames.end())
                    p.opNames.push_back(name);
            }
            p.ops.push_back(std::move(def));
        }
    }

    void SlotWrites()
    {
        p.slotWrites.resize(d.slotWrites.size());
        for (size_t i = 0; i < d.slotWrites.size(); ++i) {
            const SlotWriteDesc &w = d.slotWrites[i];
            SlotWriteDef &def = p.slotWrites[i];
            def.slot = w.slot;
            if (w.slot >= d.slots.size()) {
                Error("bad-index",
                      "slot write #" + std::to_string(i) + " names slot " +
                      std::to_string(w.slot) + ", outside the " +
                      std::to_string(d.slots.size()) + " slots");
                Want(w.source, "slot write #" + std::to_string(i), "source",
                     true, {});
                continue;
            }
            const std::string owner =
                "slot write #" + std::to_string(i) + " to " + SlotName(w.slot);
            slotWriters[w.slot].push_back("slot write #" + std::to_string(i));
            if (TypeOk(d.slots[w.slot].type))
                def.source = Want(w.source, owner, "source", true,
                                  {d.slots[w.slot].type});
            else
                def.source = Want(w.source, owner, "source", true, {});
        }
    }

    void Machines()
    {
        p.machines.resize(d.machines.size());
        p.states.resize(d.states.size());
        for (size_t m = 0; m < d.machines.size(); ++m) {
            const MachineDesc &mc = d.machines[m];
            MachineDef &def = p.machines[m];
            def.label = mc.label;
            def.initialState = mc.initialState;
            def.parentState = mc.parentState;
            def.maxTransitionsPerTick = mc.maxTransitionsPerTick;
            if (mc.maxTransitionsPerTick < 1)
                Error("bad-value", MachineName(m) +
                                   " allows no transitions per tick; "
                                   "maxTransitionsPerTick must be at least 1");
            else if (mc.maxTransitionsPerTick > kMaxTransitionsPerTick)
                Error("bad-value",
                      MachineName(m) + " allows " +
                      std::to_string(mc.maxTransitionsPerTick) +
                      " transitions per tick; maxTransitionsPerTick is at most " +
                      std::to_string(kMaxTransitionsPerTick));
            if (mc.parentState == kNone)
                continue;
            if (mc.parentState >= d.states.size()) {
                Error("bad-index",
                      MachineName(m) + " names parent state " +
                      std::to_string(mc.parentState) + ", outside the " +
                      std::to_string(d.states.size()) + " states");
                continue;
            }
            StateDef &parent = p.states[mc.parentState];
            if (parent.childMachine != kNone)
                Error("bad-index",
                      StateName(mc.parentState) + " is the parent of both " +
                      MachineName(parent.childMachine) + " and " +
                      MachineName(m) + "; a state holds one child machine");
            else
                parent.childMachine = uint32_t(m);
        }
    }

    void States()
    {
        outputNamed.assign(d.outputs.size(), 0);
        for (size_t s = 0; s < d.states.size(); ++s) {
            const StateDesc &st = d.states[s];
            StateDef &def = p.states[s];
            def.label = st.label;
            def.machine = st.machine;
            def.resetOnEnter = st.resetOnEnter;
            def.minTicks = Ticks(st.minDuration, StateName(s), "minimum duration");
            if (st.machine >= d.machines.size())
                Error("bad-index",
                      StateName(s) + " names machine " +
                      std::to_string(st.machine) + ", outside the " +
                      std::to_string(d.machines.size()) + " machines");
            else
                p.machines[st.machine].states.push_back(uint32_t(s));
            const std::pair<const char *, const std::vector<uint32_t> *> lists[] = {
                {"onEnter", &st.onEnter},
                {"onUpdate", &st.onUpdate},
                {"onExit", &st.onExit}};
            for (const auto &list : lists)
                for (uint32_t o : *list.second) {
                    if (o >= d.outputs.size())
                        Error("bad-index",
                              StateName(s) + " " + list.first + " names output " +
                              std::to_string(o) + ", outside the " +
                              std::to_string(d.outputs.size()) + " outputs");
                    else
                        outputNamed[o] = 1;
                }
            def.onEnter = st.onEnter;
            def.onUpdate = st.onUpdate;
            def.onExit = st.onExit;
        }
    }

    void MachineLinks()
    {
        const size_t machines = d.machines.size();
        for (size_t m = 0; m < machines; ++m) {
            const MachineDesc &mc = d.machines[m];
            if (mc.initialState >= d.states.size())
                Error("bad-index",
                      MachineName(m) + " names initial state " +
                      (mc.initialState == kNone
                           ? std::string("none")
                           : std::to_string(mc.initialState)) +
                      "; it must be one of its own states");
            else if (d.states[mc.initialState].machine != m)
                Error("bad-index",
                      MachineName(m) + " initial " + StateName(mc.initialState) +
                      " is not one of its states");
        }

        // A machine may not sit, directly or through other machines, under
        // one of its own states, and nesting is at most kMaxMachineDepth
        // deep. One walk up from every machine, each machine visited once:
        // 0 not seen, 1 on the walk in progress, 2 done.
        auto parentOf = [&](size_t m) -> size_t {
            const uint32_t parent = d.machines[m].parentState;
            if (parent >= d.states.size() || d.states[parent].machine >= machines)
                return machines;
            return d.states[parent].machine;
        };
        std::vector<uint8_t> colour(machines, 0), inLoop(machines, 0);
        std::vector<uint32_t> depth(machines, 0); // 0 below a loop
        std::vector<size_t> path;
        for (size_t start = 0; start < machines; ++start) {
            path.clear();
            size_t m = start;
            while (m < machines && colour[m] == 0) {
                colour[m] = 1;
                path.push_back(m);
                m = parentOf(m);
            }
            size_t loopFrom = path.size();
            if (m < machines && colour[m] == 1)
                loopFrom = size_t(std::find(path.begin(), path.end(), m) -
                                  path.begin());
            const bool rooted = m == machines || depth[m] != 0;
            uint32_t at = m < machines ? depth[m] : 0;
            for (size_t k = path.size(); k-- > 0;) {
                const size_t done = path[k];
                colour[done] = 2;
                if (k >= loopFrom)
                    inLoop[done] = 1;
                else if (rooted && loopFrom == path.size())
                    depth[done] = ++at;
            }
        }
        // A loop is reported at the lowest machine index on it.
        for (size_t m = 0; m < machines; ++m) {
            if (inLoop[m] == 1) {
                Error("bad-index",
                      MachineName(m) + " is nested under one of its own states "
                      "(through parent " + StateName(d.machines[m].parentState) +
                      ")");
                for (size_t cur = m; inLoop[cur] == 1; cur = parentOf(cur))
                    inLoop[cur] = 2;
            }
            if (depth[m] == kMaxMachineDepth + 1)
                Error("bad-value",
                      MachineName(m) + " is nested " + std::to_string(depth[m]) +
                      " machines deep; the limit is " +
                      std::to_string(kMaxMachineDepth));
        }

        if (d.entryMachine == kNone) {
            if (machines)
                Error("bad-index", "the brain has " + std::to_string(machines) +
                                   " state machines but names no entry machine");
        } else if (d.entryMachine >= machines) {
            Error("bad-index",
                  "the brain names entry machine " + std::to_string(d.entryMachine) +
                  ", outside the " + std::to_string(machines) + " machines");
        } else if (d.machines[d.entryMachine].parentState != kNone) {
            Error("bad-index",
                  "entry " + MachineName(d.entryMachine) +
                  " is nested under a state; the entry machine must be top-level");
        }
    }

    void Transitions()
    {
        const size_t count = d.transitions.size();
        p.transitions.resize(count);
        transitionOk.assign(count, 0);
        for (size_t t = 0; t < count; ++t) {
            const TransitionDesc &tr = d.transitions[t];
            TransitionDef &def = p.transitions[t];
            const std::string owner = Named("transition", tr.label, t);
            def.label = tr.label;
            def.to = tr.to;
            def.priority = tr.priority;
            def.curve = tr.curve;
            def.mode = tr.mode;
            def.interruptible = tr.interruptible;
            Enum(tr.curve, BlendCurve::EaseOut, owner, "blend curve");
            Enum(tr.mode, BlendMode::Inertialize, owner, "blend mode");
            def.blendTicks = Ticks(tr.blendTime, owner, "blend time");
            def.guard = Want(tr.guard, owner, "guard", false, {ValueType::Bool});

            bool ok = true;
            if (tr.to >= d.states.size()) {
                Error("bad-index",
                      owner + " names target state " +
                      (tr.to == kNone ? std::string("none") : std::to_string(tr.to)) +
                      ", outside the " + std::to_string(d.states.size()) +
                      " states");
                ok = false;
            }
            // A fromAny transition may leave `from` unset; its machine is
            // then its target's.
            const bool needFrom = !(tr.fromAny && tr.from == kNone);
            if (needFrom && tr.from >= d.states.size()) {
                Error("bad-index",
                      owner + " names source state " +
                      (tr.from == kNone ? std::string("none")
                                        : std::to_string(tr.from)) +
                      ", outside the " + std::to_string(d.states.size()) +
                      " states");
                ok = false;
            }
            if (ok && d.states[tr.to].machine >= d.machines.size())
                ok = false; // the state's machine index was reported
            if (ok && needFrom &&
                d.states[tr.from].machine != d.states[tr.to].machine) {
                Error("bad-index",
                      owner + " goes from " + StateName(tr.from) + " to " +
                      StateName(tr.to) +
                      ", which is not a state of the same machine");
                ok = false;
            }
            transitionOk[t] = ok;
        }

        // Authored order first, then a stable sort by priority: ties keep
        // authored order.
        for (size_t t = 0; t < count; ++t) {
            if (!transitionOk[t])
                continue;
            const TransitionDesc &tr = d.transitions[t];
            if (!tr.fromAny) {
                p.states[tr.from].transitions.push_back(uint32_t(t));
                continue;
            }
            for (uint32_t s : p.machines[d.states[tr.to].machine].states)
                if (s != tr.to)
                    p.states[s].transitions.push_back(uint32_t(t));
        }
        for (StateDef &st : p.states)
            std::stable_sort(st.transitions.begin(), st.transitions.end(),
                             [this](uint32_t a, uint32_t b) {
                                 return d.transitions[a].priority >
                                        d.transitions[b].priority;
                             });
    }

    bool RigInput(uint32_t input, const std::string &owner, const char *what,
                  bool optional)
    {
        if (input == kNone && optional)
            return true;
        if (input < d.rigInputCount)
            return true;
        Error("bad-index",
              owner + " names " + what + " " +
              (input == kNone ? std::string("none") : std::to_string(input)) +
              ", outside the rig's " + std::to_string(d.rigInputCount) +
              " host inputs");
        return false;
    }

    /// Fields the output's kind does not use are left at OutputDef's
    /// defaults (and their refs unread), as program.h says.
    void Outputs()
    {
        p.outputs.resize(d.outputs.size());
        bindingTyped.assign(d.outputs.size(), 0);
        bindingType.assign(d.outputs.size(), ValueType::Float);
        for (size_t i = 0; i < d.outputs.size(); ++i) {
            const OutputDesc &o = d.outputs[i];
            OutputDef &def = p.outputs[i];
            const std::string owner = OutputName(i);
            def.kind = o.kind;
            def.label = o.label;
            def.always = !outputNamed[i];
            switch (o.kind) {
            case OutputKind::RigBinding: {
                ValueType type = ValueType::Float;
                bool known = false;
                def.source = Want(o.source, owner, "source", true, {}, &type, &known);
                def.rigInput = o.rigInput;
                def.hostKind = o.hostKind;
                RigInput(o.rigInput, owner, "rig input", false);
                bindingTyped[i] = known && TypeOk(type);
                bindingType[i] = type;
                if (known && TypeOk(type) && !CanWriteHostKind(type, o.hostKind))
                    Error("type-mismatch",
                          "source of " + owner + " is " + ValueTypeName(type) +
                          ", which cannot be written to a rig input of kind " +
                          HostKindName(o.hostKind) + " (" +
                          std::to_string(unsigned(o.hostKind)) + ")");
                Enum(o.targetKind, TargetKind::HostInput, owner, "target kind");
                Enum(o.space, Space::Parent, owner, "space");
                def.targetKind = o.targetKind;
                def.space = o.space;
                def.weight = Want(o.weight, owner, "weight", false,
                                  {ValueType::Float});
                def.smoothing = Narrow(o.smoothing, owner, "smoothing", false);
                def.holdOnExit = o.holdOnExit;
                break;
            }
            case OutputKind::LayerDrive:
                def.source = Want(o.source, owner, "source", false,
                                  {ValueType::Float});
                def.rigInput = o.rigInput;
                def.hostKind = o.hostKind;
                RigInput(o.rigInput, owner, "rig input", false);
                if (!IsScalarFloatHostKind(o.hostKind))
                    Error("type-mismatch",
                          owner + " drives a rig input of kind " +
                          HostKindName(o.hostKind) + " (" +
                          std::to_string(unsigned(o.hostKind)) +
                          "); a layer weight must be double or float");
                def.value = Narrow(o.value, owner, "value", true);
                def.fadeTicks = Ticks(o.fadeTime, owner, "fade time");
                def.rangeMin = Narrow(o.rangeMin, owner, "range minimum", true);
                def.rangeMax = Narrow(o.rangeMax, owner, "range maximum", true);
                if (std::isfinite(o.rangeMin) && std::isfinite(o.rangeMax) &&
                    o.rangeMin > o.rangeMax)
                    Error("bad-value",
                          owner + " range [" + std::to_string(o.rangeMin) + ", " +
                          std::to_string(o.rangeMax) + "] is not ordered");
                break;
            case OutputKind::Event:
                def.trigger = Want(o.trigger, owner, "trigger", true,
                                   {ValueType::Bool});
                Enum(o.edge, EventEdge::Level, owner, "edge");
                def.edge = o.edge;
                def.windowTicks = Ticks(o.window, owner, "window");
                for (uint32_t s : o.payloadSlots) {
                    if (s >= d.slots.size())
                        Error("bad-index",
                              owner + " names payload slot " + std::to_string(s) +
                              ", outside the " + std::to_string(d.slots.size()) +
                              " slots");
                    else
                        slotRead[s] = 1;
                }
                def.payloadSlots = o.payloadSlots;
                break;
            case OutputKind::Locomotion:
                Enum(o.mode, LocomotionMode::Learned, owner, "locomotion mode");
                def.mode = o.mode;
                def.move = Want(o.move, owner, "move", true,
                                {ValueType::Float2, ValueType::Float3});
                def.rootInput = o.rootInput;
                def.rootHostKind = o.rootHostKind;
                RigInput(o.rootInput, owner, "root input", true);
                // The root takes the velocity, a Float3.
                if (o.rootInput != kNone &&
                    !CanWriteHostKind(ValueType::Float3, o.rootHostKind))
                    Error("type-mismatch",
                          owner + " names a root input of kind " +
                          HostKindName(o.rootHostKind) + " (" +
                          std::to_string(unsigned(o.rootHostKind)) +
                          "); a root input must be vec3d, vec3f or matrix4d");
                def.maxSpeed = Narrow(o.maxSpeed, owner, "max speed", false);
                def.maxAccel = Narrow(o.maxAccel, owner, "max acceleration", false);
                def.turnRate = Narrow(o.turnRate, owner, "turn rate", false);
                def.deterministic = o.deterministic;
                break;
            default:
                Error("bad-value", owner + " has an unknown kind (" +
                                   std::to_string(unsigned(uint8_t(o.kind))) + ")");
            }
        }
        SharedRigInputs();
    }

    /// The outputs that write one rig host input must be of one output
    /// kind and agree on the input's host kind, and RigBindings sharing an
    /// input must have sources of one value type, or they could not blend.
    /// Each output is compared with the first output on its input.
    void SharedRigInputs()
    {
        static const char *const kinds[] = {"a rig binding", "a layer drive",
                                            "an event", "a locomotion root"};
        std::vector<std::pair<uint32_t, uint32_t>> firstUse; // rig input, output
        for (size_t i = 0; i < d.outputs.size(); ++i) {
            const OutputDesc &o = d.outputs[i];
            uint32_t input = kNone;
            uint8_t hostKind = o.hostKind;
            if (o.kind == OutputKind::RigBinding || o.kind == OutputKind::LayerDrive) {
                input = o.rigInput;
            } else if (o.kind == OutputKind::Locomotion) {
                input = o.rootInput;
                hostKind = o.rootHostKind;
            }
            if (input == kNone)
                continue;
            auto it = std::find_if(firstUse.begin(), firstUse.end(),
                                   [input](const std::pair<uint32_t, uint32_t> &u) {
                                       return u.first == input;
                                   });
            if (it == firstUse.end()) {
                firstUse.emplace_back(input, uint32_t(i));
                continue;
            }
            const size_t f = it->second;
            const OutputDesc &first = d.outputs[f];
            const uint8_t firstKind = first.kind == OutputKind::Locomotion
                                          ? first.rootHostKind
                                          : first.hostKind;
            const std::string both = OutputName(f) + " and " + OutputName(i) +
                                     " both write rig input " +
                                     std::to_string(input);
            if (first.kind != o.kind) {
                Error("shared-rig-input",
                      both + ", one as " + kinds[uint8_t(first.kind)] +
                      " and the other as " + kinds[uint8_t(o.kind)] +
                      "; outputs of different kinds cannot share a rig input");
            } else if (firstKind != hostKind) {
                Error("type-mismatch",
                      both + " but disagree on its kind: " +
                      HostKindName(firstKind) + " (" +
                      std::to_string(unsigned(firstKind)) + ") and " +
                      HostKindName(hostKind) + " (" +
                      std::to_string(unsigned(hostKind)) + ")");
            } else if (o.kind == OutputKind::RigBinding && bindingTyped[f] &&
                       bindingTyped[i] && bindingType[f] != bindingType[i]) {
                Error("type-mismatch",
                      both + " but their sources are " +
                      ValueTypeName(bindingType[f]) + " and " +
                      ValueTypeName(bindingType[i]) +
                      "; bindings that share an input blend and need one "
                      "value type");
            }
        }
    }

    void Taps()
    {
        p.taps.resize(d.taps.size());
        for (size_t i = 0; i < d.taps.size(); ++i) {
            const TapDesc &t = d.taps[i];
            TapDef &def = p.taps[i];
            const std::string owner = Named("tap", t.label, i);
            def.rigOpOutput = t.rigOpOutput;
            def.slot = t.slot;
            def.reduce = t.reduce;
            def.confidence = t.confidence;
            def.label = t.label;
            Enum(t.reduce, TapReduce::Max, owner, "reduce rule");
            const bool typeOk = TypeOk(t.type);
            if (!typeOk)
                Error("bad-value", owner + " has an unknown type");
            if (t.slot >= d.slots.size()) {
                Error("bad-index", owner + " names slot " + std::to_string(t.slot) +
                                   ", outside the " +
                                   std::to_string(d.slots.size()) + " slots");
            } else {
                slotWriters[t.slot].push_back(owner);
                const ValueType st = d.slots[t.slot].type;
                if (typeOk && TypeOk(st) && st != t.type)
                    Error("type-mismatch",
                          owner + " is " + ValueTypeName(t.type) + " but its " +
                          SlotName(t.slot) + " is " + ValueTypeName(st));
            }
            if (t.rigOpOutput >= d.rigOpOutputCount)
                Error("bad-index",
                      owner + " names rig op output " +
                      (t.rigOpOutput == kNone ? std::string("none")
                                              : std::to_string(t.rigOpOutput)) +
                      ", outside the rig's " + std::to_string(d.rigOpOutputCount) +
                      " published op outputs");
            if (!(t.confidence >= 0 && t.confidence <= 1))
                Error("bad-value", owner + " confidence " +
                                   std::to_string(t.confidence) +
                                   " is not in [0, 1]");
            if (!typeOk)
                continue;
            if ((t.reduce == TapReduce::Any || t.reduce == TapReduce::All) &&
                t.type != ValueType::Bool)
                Error("type-mismatch",
                      owner + " is " + ValueTypeName(t.type) +
                      "; reducing with any/all needs bool");
            if ((t.reduce == TapReduce::Min || t.reduce == TapReduce::Max) &&
                t.type != ValueType::Float && t.type != ValueType::Int)
                Error("type-mismatch",
                      owner + " is " + ValueTypeName(t.type) +
                      "; reducing with min/max needs float or int");
        }
    }

    void Sensors()
    {
        p.sensors.resize(d.sensors.size());
        for (size_t i = 0; i < d.sensors.size(); ++i) {
            const SensorDesc &s = d.sensors[i];
            SensorDef &def = p.sensors[i];
            const std::string owner = Named("sensor", s.label, i);
            Enum(s.kind, SensorKind::Proximity, owner, "kind");
            def.kind = s.kind;
            def.range = Narrow(s.range, owner, "range", false);
            def.fov = Narrow(s.fov, owner, "field of view", false);
            def.originInput = s.originInput;
            def.filterTags = s.filterTags;
            def.resultSlot = s.resultSlot;
            def.label = s.label;
            RigInput(s.originInput, owner, "origin input", true);
            if (s.resultSlot >= d.slots.size())
                Error("bad-index",
                      owner + " names result slot " +
                      (s.resultSlot == kNone ? std::string("none")
                                             : std::to_string(s.resultSlot)) +
                      ", outside the " + std::to_string(d.slots.size()) + " slots");
            else
                slotWriters[s.resultSlot].push_back(owner);
            if (!std::isfinite(s.rate) || s.rate <= 0) {
                Error("bad-value", owner + " rate " + std::to_string(s.rate) +
                                   " Hz is not positive and finite");
            } else if (tickRateOk) {
                if (s.rate > d.tickRate)
                    Error("bad-value",
                          owner + " rate " + std::to_string(s.rate) +
                          " Hz is above the tick rate " +
                          std::to_string(d.tickRate) + " Hz");
                else
                    def.periodTicks = uint32_t(std::min(
                        4294967294.0,
                        std::max(1.0, std::round(d.tickRate / s.rate))));
            }
        }
    }

    void Goals()
    {
        p.goals.resize(d.goals.size());
        for (size_t i = 0; i < d.goals.size(); ++i) {
            const GoalDesc &g = d.goals[i];
            GoalDef &def = p.goals[i];
            const std::string owner = Named("goal", g.label, i);
            def.label = g.label;
            def.score = Want(g.score, owner, "score", true, {ValueType::Float});
            def.weight = Narrow(g.weight, owner, "weight", true);
            def.commitTicks = Ticks(g.commitTime, owner, "commit time");
            def.enterState = g.enterState;
            if (g.enterState >= d.states.size())
                Error("bad-index",
                      owner + " names enter state " +
                      (g.enterState == kNone ? std::string("none")
                                             : std::to_string(g.enterState)) +
                      ", outside the " + std::to_string(d.states.size()) +
                      " states");
            else if (d.entryMachine == kNone ||
                     d.states[g.enterState].machine != d.entryMachine)
                Error("bad-index",
                      owner + " enters " + StateName(g.enterState) +
                      ", which is not a state of the entry machine");
        }
    }

    void Manip()
    {
        p.manipHeldSlot = d.manipHeldSlot;
        if (d.manipHeldSlot == kNone)
            return;
        if (d.manipHeldSlot >= d.slots.size()) {
            Error("bad-index",
                  "the manip held slot is " + std::to_string(d.manipHeldSlot) +
                  ", outside the " + std::to_string(d.slots.size()) + " slots");
            return;
        }
        slotWriters[d.manipHeldSlot].push_back("the manip held flag");
        if (d.slots[d.manipHeldSlot].type != ValueType::Bool)
            Error("type-mismatch",
                  "the manip held " + SlotName(d.manipHeldSlot) + " is " +
                  ValueTypeName(d.slots[d.manipHeldSlot].type) +
                  "; it must be bool");
    }

    void SlotWriters()
    {
        for (size_t s = 0; s < d.slots.size(); ++s) {
            const std::vector<std::string> &writers = slotWriters[s];
            if (writers.size() < 2 || d.slots[s].merge != MergeRule::None)
                continue;
            std::string list;
            for (const std::string &w : writers)
                list += (list.empty() ? "" : ", ") + w;
            Error("slot-writers",
                  SlotName(s) + " has " + std::to_string(writers.size()) +
                  " writers in a tick (" + list + ") and declares no merge rule");
        }
    }

    void Warnings()
    {
        for (size_t s = 0; s < d.slots.size(); ++s)
            if (!slotRead[s] && slotWriters[s].empty())
                Warn("unused-slot", SlotName(s) + " is never read or written");

        std::vector<uint8_t> reached(d.states.size(), 0);
        for (const MachineDesc &m : d.machines)
            reached[m.initialState] = 1;
        for (const TransitionDesc &t : d.transitions)
            reached[t.to] = 1;
        for (const GoalDesc &g : d.goals)
            reached[g.enterState] = 1;
        for (size_t s = 0; s < d.states.size(); ++s)
            if (!reached[s])
                Warn("unreachable-state",
                     StateName(s) + " of " + MachineName(d.states[s].machine) +
                     " is not an initial state and no transition or goal "
                     "enters it");

        // Only the entry machine and the machines nested under its states
        // run.
        for (size_t m = 0; m < d.machines.size(); ++m)
            if (d.machines[m].parentState == kNone && m != d.entryMachine)
                Warn("unused-machine",
                     MachineName(m) + " is top-level but is not the entry "
                     "machine (" + MachineName(d.entryMachine) +
                     "); it never runs and the outputs its states name stay "
                     "off");

        // Fields the runtime stores and does not apply yet. Space::Character
        // is the default and is not reported: no space is converted.
        for (size_t i = 0; i < d.outputs.size(); ++i) {
            const OutputDesc &o = d.outputs[i];
            if (o.kind == OutputKind::RigBinding && o.space == Space::Parent)
                Warn("not-implemented",
                     OutputName(i) + " asks for parent space; spaces are "
                     "stored but not applied yet, and its value is written "
                     "to the rig input as given");
            if (o.kind != OutputKind::Locomotion)
                continue;
            if (o.mode == LocomotionMode::RootMotion ||
                o.mode == LocomotionMode::Learned)
                Warn("not-implemented",
                     OutputName(i) + " uses locomotion mode " +
                     (o.mode == LocomotionMode::RootMotion ? "RootMotion"
                                                           : "Learned") +
                     ", which computes a velocity and moves nothing yet");
            if (!o.deterministic)
                Warn("not-implemented",
                     OutputName(i) + " sets deterministic to false; the "
                     "flag is stored but not applied yet, and the output "
                     "runs deterministically");
        }

        if (d.sources.empty()) {
            std::string list;
            for (size_t c = 0; c < d.channels.size(); ++c)
                if (d.channels[c].direction == ChannelDirection::In)
                    list += (list.empty() ? "" : ", ") +
                            Named("channel", d.channels[c].label, c);
            if (!list.empty())
                Warn("no-sources", "the brain has in channels (" + list +
                                   ") but no source to write them");
        }
    }
};

} // namespace

bool
Compile(const BrainDesc &desc, Program *program,
        std::vector<Diagnostic> *diagnostics)
{
    Compiler compiler(desc);
    return compiler.Run(program, diagnostics);
}

} // namespace brain
