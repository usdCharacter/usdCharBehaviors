#include "brainBinary/binary.h"

#include "brainBinary/hostKinds.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <utility>
#include <vector>

namespace brain {
namespace {

struct Checker {
    const Program &p;
    std::string *error;
    bool ok = true;

    bool Fail(const std::string &what)
    {
        if (ok && error)
            *error = what;
        ok = false;
        return false;
    }
    bool Index(uint32_t index, size_t count, const char *what,
               const std::string &owner, bool optional = false)
    {
        if (optional && index == kNone)
            return true;
        if (index < count)
            return true;
        std::ostringstream s;
        s << what << " index " << index << " of '" << owner
          << "' is outside its table of " << count;
        return Fail(s.str());
    }
    bool ValueOk(const Value &v, const char *what, const std::string &owner)
    {
        if (uint8_t(v.type) >= kValueTypeCount)
            return Fail(std::string(what) + " of '" + owner +
                        "' has an unknown value type");
        return true;
    }
    // Type of a ref, when the tables give it.
    bool RefType(const Ref &r, ValueType *type, const char *what,
                 const std::string &owner)
    {
        switch (r.kind) {
        case RefKind::None:
            return false;
        case RefKind::Const:
            if (!ValueOk(r.constant, what, owner))
                return false;
            *type = r.constant.type;
            return true;
        case RefKind::Slot:
            if (!Index(r.index, p.slots.size(), what, owner))
                return false;
            *type = p.slots[r.index].type;
            return true;
        case RefKind::Wire:
            if (!Index(r.index, p.wires.size(), what, owner))
                return false;
            *type = p.wires[r.index];
            return true;
        }
        Fail(std::string(what) + " of '" + owner + "' has an unknown ref kind");
        return false;
    }
    void RefIs(const Ref &r, ValueType want, const char *what,
               const std::string &owner, bool optional)
    {
        if (r.kind == RefKind::None) {
            if (!optional)
                Fail(std::string(what) + " of '" + owner + "' is not set");
            return;
        }
        ValueType t;
        if (RefType(r, &t, what, owner) && t != want)
            Fail(std::string(what) + " of '" + owner + "' is " +
                 ValueTypeName(t) + ", expected " + ValueTypeName(want));
    }
    void RefAny(const Ref &r, const char *what, const std::string &owner)
    {
        ValueType t;
        if (r.kind != RefKind::None)
            RefType(r, &t, what, owner);
    }

    bool Limit(size_t count, uint32_t limit, const char *table)
    {
        if (count <= limit)
            return true;
        return Fail(std::string("the ") + table + " table has " +
                    std::to_string(count) + " entries, the limit is " +
                    std::to_string(limit));
    }

    /// The machine a machine is nested in, or kNone for a top-level one
    /// and for indices the tables do not hold.
    uint32_t ParentMachine(uint32_t m) const
    {
        const uint32_t ps = p.machines[m].parentState;
        if (ps >= p.states.size() || p.states[ps].machine >= p.machines.size())
            return kNone;
        return p.states[ps].machine;
    }

    /// Nesting among all machines, reachable or not: no machine is inside
    /// itself, and none is deeper than kMaxMachineDepth. Fills \p reachable
    /// with whether each machine is the entry machine or nested in it.
    void Nesting(std::vector<uint8_t> *reachable)
    {
        const size_t count = p.machines.size();
        // 0 not seen, 1 on the walk in progress, 2 done.
        std::vector<uint8_t> colour(count, 0);
        std::vector<uint32_t> depth(count, 0);
        std::vector<uint32_t> path;
        reachable->assign(count, 0);
        for (size_t start = 0; start < count; ++start) {
            path.clear();
            uint32_t m = uint32_t(start);
            while (m != kNone && colour[m] == 0) {
                colour[m] = 1;
                path.push_back(m);
                m = ParentMachine(m);
            }
            if (m != kNone && colour[m] == 1) {
                Fail("machine '" + p.machines[m].label +
                     "' is nested inside itself");
                for (uint32_t done : path)
                    colour[done] = 2;
                continue;
            }
            // \p m is the nearest ancestor already done, or none.
            uint32_t d = m == kNone ? 0 : depth[m];
            uint8_t reach = m == kNone ? 0 : (*reachable)[m];
            for (size_t k = path.size(); k-- > 0;) {
                const uint32_t done = path[k];
                depth[done] = ++d;
                if (done == p.entryMachine)
                    reach = 1;
                (*reachable)[done] = reach;
                colour[done] = 2;
                if (d == kMaxMachineDepth + 1)
                    Fail("machine '" + p.machines[done].label +
                         "' is nested deeper than " +
                         std::to_string(kMaxMachineDepth) + " machines");
            }
        }
    }

    static std::string Kind(uint8_t hostKind)
    {
        return std::string(HostKindName(hostKind)) + " (" +
               std::to_string(unsigned(hostKind)) + ")";
    }

    /// The outputs that write one rig host input must be of one output
    /// kind and agree on the input's host kind, and RigBindings sharing an
    /// input must have sources of one value type, or they could not blend.
    /// A clip input of a LayerDrive and an input of an inertializer are
    /// written by that one user alone.
    void SharedRigInputs()
    {
        struct Use {
            uint32_t rigInput;
            uint32_t output;
            uint8_t hostKind;
            bool typed;
            ValueType type;
        };
        // (rig input, who), for the inputs that take one writer.
        std::vector<std::pair<uint32_t, std::string>> alone;
        for (const OutputDef &o : p.outputs) {
            if (o.kind != OutputKind::LayerDrive)
                continue;
            for (uint32_t input : {o.clipTimeInput, o.clipWeightInput,
                                   o.clipParamInput, o.clipParamInputY})
                if (input != kNone)
                    alone.emplace_back(input, "a clip input of layer drive '" +
                                                  o.label + "'");
        }
        for (const InertializeDef &i : p.inertializers)
            for (uint32_t input : {i.triggerInput, i.durationInput})
                if (input != kNone)
                    alone.emplace_back(input, "an input of inertializer '" +
                                                  i.label + "'");
        std::stable_sort(alone.begin(), alone.end(),
                         [](const auto &a, const auto &b) {
                             return a.first < b.first;
                         });
        for (size_t k = 1; k < alone.size(); ++k)
            if (alone[k].first == alone[k - 1].first)
                Fail("rig input " + std::to_string(alone[k].first) + " is " +
                     alone[k - 1].second + " and " + alone[k].second +
                     "; such an input takes one writer");
        const auto takesOne = [&alone](uint32_t input) -> const std::string * {
            auto it = std::lower_bound(
                alone.begin(), alone.end(), input,
                [](const auto &a, uint32_t i) { return a.first < i; });
            return it != alone.end() && it->first == input ? &it->second
                                                           : nullptr;
        };
        std::vector<Use> uses;
        for (size_t i = 0; i < p.outputs.size(); ++i) {
            const OutputDef &o = p.outputs[i];
            Use use{kNone, uint32_t(i), o.hostKind, false, ValueType::Float};
            switch (o.kind) {
            case OutputKind::RigBinding:
                use.rigInput = o.rigInput;
                use.typed = SourceType(o.source, &use.type);
                break;
            case OutputKind::LayerDrive:
                use.rigInput = o.rigInput;
                break;
            case OutputKind::Locomotion:
                use.rigInput = o.rootInput;
                use.hostKind = o.rootHostKind;
                break;
            default:
                break;
            }
            if (use.rigInput != kNone) {
                if (const std::string *who = takesOne(use.rigInput))
                    Fail("output '" + o.label + "' writes rig input " +
                         std::to_string(use.rigInput) + ", which is " + *who +
                         "; such an input takes one writer");
                uses.push_back(use);
            }
        }
        std::stable_sort(uses.begin(), uses.end(), [](const Use &a, const Use &b) {
            return a.rigInput < b.rigInput;
        });
        for (size_t k = 1; k < uses.size(); ++k) {
            // Each output is compared with the first one on its input.
            size_t first = k - 1;
            while (first > 0 && uses[first - 1].rigInput == uses[k].rigInput)
                --first;
            const Use &a = uses[first], &b = uses[k];
            if (a.rigInput != b.rigInput)
                continue;
            const OutputDef &oa = p.outputs[a.output], &ob = p.outputs[b.output];
            const std::string both = "outputs '" + oa.label + "' and '" +
                                     ob.label + "' share rig input " +
                                     std::to_string(a.rigInput);
            if (oa.kind != ob.kind)
                Fail(both + " but are of different output kinds");
            else if (a.hostKind != b.hostKind)
                Fail(both + " but disagree on its kind: " + Kind(a.hostKind) +
                     " and " + Kind(b.hostKind));
            else if (a.typed && b.typed && a.type != b.type)
                Fail(both + " but their sources are " + ValueTypeName(a.type) +
                     " and " + ValueTypeName(b.type) + ", which cannot blend");
        }
    }

    void FiniteAbove(double v, double low, bool inclusive, const char *what,
                     const std::string &owner)
    {
        if (!std::isfinite(v) || v < low || (!inclusive && v == low))
            Fail(std::string(what) + " of '" + owner + "' is " +
                 std::to_string(v) + "; it must be finite and " +
                 (inclusive ? "at least " : "above ") + std::to_string(low));
    }

    /// The clip fields of an output: unset on anything but a clip drive,
    /// and on a clip drive what the runtime's clip time needs.
    void Clip(const OutputDef &o)
    {
        const bool clip =
            o.kind == OutputKind::LayerDrive && o.clipTimeInput != kNone;
        if (!clip) {
            if (o.clipTimeInput != kNone || o.clipWeightInput != kNone ||
                o.clipParamInput != kNone || o.clipParamInputY != kNone ||
                o.clipLength != 0 || o.rate.kind != RefKind::None ||
                o.param.kind != RefKind::None || o.syncGroup != kNone)
                Fail("output '" + o.label + "' has clip fields but is not a "
                     "layer drive with a clip time input");
            return;
        }
        const std::string who = "layer drive '" + o.label + "'";
        const auto scalar = [&](uint8_t kind, const char *what) {
            if (!IsScalarFloatHostKind(kind))
                Fail(who + " " + what + " input is of kind " + Kind(kind) +
                     "; it must be double or float");
        };
        scalar(o.clipTimeHostKind, "clip time");
        if (o.clipWeightInput != kNone)
            scalar(o.clipWeightHostKind, "clip weight");
        // At least half a clip unit and at most kMaxClipTicks ticks.
        const double ticks = o.clipLength * p.tickRate;
        if (!std::isfinite(o.clipLength) || !(o.clipLength > 0) ||
            !(ticks * double(kClipUnitsPerTick) >= 0.5) ||
            !(ticks <= double(kMaxClipTicks)))
            Fail(who + " clip length " + std::to_string(o.clipLength) +
                 " s is not above 0 and at most " +
                 std::to_string(kMaxClipTicks) + " ticks");
        RefIs(o.rate, ValueType::Float, "rate", o.label, true);
        if (!std::isfinite(o.rateValue))
            Fail(who + " rate is not finite");
        ValueType t = ValueType::Float;
        if (o.param.kind == RefKind::None) {
            if (o.clipParamInput != kNone || o.clipParamInputY != kNone)
                Fail(who + " names a clip parameter input but has no param");
        } else if (RefType(o.param, &t, "param", o.label)) {
            if (t != ValueType::Float && t != ValueType::Float2)
                Fail(who + " param must be float or float2");
            else if (o.clipParamInput == kNone ||
                     (t == ValueType::Float2) != (o.clipParamInputY != kNone))
                Fail(who + " param is " + ValueTypeName(t) +
                     " but its clip parameter inputs do not match: a float "
                     "takes one, a float2 two");
            if (o.clipParamInput != kNone)
                scalar(o.clipParamHostKind, "clip parameter");
            if (o.clipParamInputY != kNone)
                scalar(o.clipParamYHostKind, "second clip parameter");
        }
        if (uint8_t(o.loop) > uint8_t(LoopMode::PingPong) ||
            uint8_t(o.syncRole) > uint8_t(SyncRole::Follower))
            Fail(who + " has an unknown loop mode or sync role");
        if (o.syncGroup != kNone) {
            if (o.syncGroup >= kMaxOutputs)
                Fail(who + " sync group " + std::to_string(o.syncGroup) +
                     " is over the limit of " + std::to_string(kMaxOutputs));
            if (o.loop == LoopMode::Once)
                Fail(who + " plays once and cannot be in a sync group");
        }
    }

    void Robot()
    {
        for (const SafetyDef &s : p.safeties) {
            for (uint32_t g : s.guards)
                if (Index(g, p.outputs.size(), "guard", s.label) &&
                    p.outputs[g].kind != OutputKind::RigBinding)
                    Fail("safety '" + s.label + "' guards output '" +
                         p.outputs[g].label + "', which is not a rig binding");
            FiniteAbove(s.maxVelocity, 0, false, "max velocity", s.label);
            FiniteAbove(s.maxTorque, 0, true, "max torque", s.label);
            FiniteAbove(s.watchdog, 0, false, "watchdog", s.label);
            if (uint8_t(s.onTrip) > uint8_t(OnTrip::ZeroTorque))
                Fail("safety '" + s.label + "' has an unknown onTrip");
            if (s.lowerLimits.size() != s.upperLimits.size())
                Fail("safety '" + s.label + "' has " +
                     std::to_string(s.lowerLimits.size()) + " lower and " +
                     std::to_string(s.upperLimits.size()) + " upper limits");
            else if (s.lowerLimits.size() > kMaxBridgeJoints)
                Fail("safety '" + s.label + "' has more than " +
                     std::to_string(kMaxBridgeJoints) + " joint limits");
            else
                for (size_t j = 0; j < s.lowerLimits.size(); ++j)
                    if (!std::isfinite(s.lowerLimits[j]) ||
                        !std::isfinite(s.upperLimits[j]) ||
                        s.lowerLimits[j] > s.upperLimits[j])
                        Fail("safety '" + s.label + "' limits of joint " +
                             std::to_string(j) + " are not finite and ordered");
        }
        for (const HardwareBridgeDef &b : p.bridges) {
            if (uint8_t(b.kind) > uint8_t(BridgeKind::Custom))
                Fail("bridge '" + b.label + "' has an unknown kind");
            if (b.safety == kNone) {
                Fail("bridge '" + b.label + "' names no safety; every "
                     "hardware bridge needs one");
                continue;
            }
            if (!Index(b.safety, p.safeties.size(), "safety", b.label))
                continue;
            FiniteAbove(b.rate, 0, false, "rate", b.label);
            if (b.rate > 100000)
                Fail("bridge '" + b.label + "' rate is above 100000 Hz");
            if (b.joints.empty() || b.joints.size() > kMaxBridgeJoints) {
                Fail("bridge '" + b.label + "' has " +
                     std::to_string(b.joints.size()) +
                     " joints; it needs 1 to " +
                     std::to_string(kMaxBridgeJoints));
                continue;
            }
            const SafetyDef &s = p.safeties[b.safety];
            if (!s.lowerLimits.empty() &&
                s.lowerLimits.size() != b.joints.size())
                Fail("bridge '" + b.label + "' has " +
                     std::to_string(b.joints.size()) + " joints but safety '" +
                     s.label + "' has limits for " +
                     std::to_string(s.lowerLimits.size()));
            std::vector<const std::string *> names;
            for (size_t j = 0; j < b.joints.size(); ++j) {
                const BridgeJointDef &joint = b.joints[j];
                const std::string who =
                    "joint " + std::to_string(j) + " of bridge '" + b.label + "'";
                if (uint8_t(joint.source) > uint8_t(JointSource::RigInput))
                    Fail(who + " has an unknown source");
                if (joint.index == kNone)
                    Fail(who + " names no rig joint, op output or rig input");
                if (joint.source != JointSource::PoseMatrix &&
                    joint.parent != kNone)
                    Fail(who + " has a parent joint but is not read from a "
                         "pose matrix");
                const float *a = joint.axis;
                if (joint.source == JointSource::PoseMatrix &&
                    !(std::isfinite(a[0]) && std::isfinite(a[1]) &&
                      std::isfinite(a[2]) &&
                      a[0] * a[0] + a[1] * a[1] + a[2] * a[2] > 0))
                    Fail(who + " has no hinge axis");
                if (joint.hardwareJoint.empty())
                    Fail(who + " has no hardware joint name");
                for (const std::string *other : names)
                    if (*other == joint.hardwareJoint)
                        Fail(who + " repeats hardware joint '" +
                             joint.hardwareJoint + "'");
                names.push_back(&joint.hardwareJoint);
            }
        }
    }

    // Type of a ref whose indices are in range; reports nothing.
    bool SourceType(const Ref &r, ValueType *type) const
    {
        switch (r.kind) {
        case RefKind::Const:
            *type = r.constant.type;
            return uint8_t(*type) < kValueTypeCount;
        case RefKind::Slot:
            if (r.index >= p.slots.size())
                return false;
            *type = p.slots[r.index].type;
            return true;
        case RefKind::Wire:
            if (r.index >= p.wires.size())
                return false;
            *type = p.wires[r.index];
            return true;
        default:
            return false;
        }
    }
};

} // namespace

bool
ValidateProgram(const Program &p, std::string *error)
{
    Checker c{p, error};
    if (p.formatVersion != kBrainFormatVersion)
        return c.Fail("program format version " +
                      std::to_string(p.formatVersion) + " is not " +
                      std::to_string(kBrainFormatVersion));
    if (!std::isfinite(p.tickRate) || p.tickRate <= 0 || p.tickRate > 1000)
        return c.Fail("tick rate must be in (0, 1000] Hz");
    // Sizes first: nothing below walks a table that is over its limit.
    if (!c.Limit(p.slots.size(), kMaxSlots, "slot") ||
        !c.Limit(p.sources.size(), kMaxSources, "source") ||
        !c.Limit(p.channels.size(), kMaxChannels, "channel") ||
        !c.Limit(p.opNames.size(), kMaxOps, "op name") ||
        !c.Limit(p.ops.size(), kMaxOps, "op") ||
        !c.Limit(p.wires.size(), kMaxWires, "wire") ||
        !c.Limit(p.slotWrites.size(), kMaxSlotWrites, "slot write") ||
        !c.Limit(p.machines.size(), kMaxMachines, "machine") ||
        !c.Limit(p.states.size(), kMaxStates, "state") ||
        !c.Limit(p.transitions.size(), kMaxTransitions, "transition") ||
        !c.Limit(p.outputs.size(), kMaxOutputs, "output") ||
        !c.Limit(p.taps.size(), kMaxTaps, "tap") ||
        !c.Limit(p.sensors.size(), kMaxSensors, "sensor") ||
        !c.Limit(p.goals.size(), kMaxGoals, "goal") ||
        !c.Limit(p.inertializers.size(), kMaxInertializers, "inertializer") ||
        !c.Limit(p.safeties.size(), kMaxSafeties, "safety") ||
        !c.Limit(p.bridges.size(), kMaxBridges, "bridge"))
        return false;
    if (uint64_t(p.opStateWords) > uint64_t(p.ops.size()) * kMaxOpStateWords)
        return c.Fail("the program has " + std::to_string(p.opStateWords) +
                      " op state words, more than its " +
                      std::to_string(p.ops.size()) + " ops can use (" +
                      std::to_string(kMaxOpStateWords) + " each)");
    if (c.Index(p.entryMachine, p.machines.size(), "entry machine", "program",
                true) &&
        p.entryMachine != kNone &&
        p.machines[p.entryMachine].parentState != kNone)
        c.Fail("entry machine '" + p.machines[p.entryMachine].label +
               "' is nested in a state");
    if (p.manipHeldSlot != kNone) {
        if (c.Index(p.manipHeldSlot, p.slots.size(), "manip held slot", "program") &&
            p.slots[p.manipHeldSlot].type != ValueType::Bool)
            c.Fail("manip held slot must be bool");
    }
    if (uint8_t(p.manipCommit) > uint8_t(ManipCommit::Layer))
        c.Fail("the manip commit is unknown");
    else if ((p.manipCommit == ManipCommit::Layer) != (p.manipLayerInput != kNone))
        c.Fail("the manip commit is 'layer' exactly when a manip layer "
               "input is named");
    if (!std::isfinite(p.innerRate) || p.innerRate < 0 || p.innerRate > 100000)
        c.Fail("the inner rate must be in [0, 100000] Hz");
    if (uint8_t(p.upAxis) > uint8_t(UpAxis::Z))
        c.Fail("the up axis is unknown");
    if (!std::isfinite(p.metersPerUnit) || !(p.metersPerUnit > 0))
        c.Fail("metersPerUnit must be finite and above 0");
    for (const SlotDef &s : p.slots) {
        if (uint8_t(s.type) >= kValueTypeCount)
            c.Fail("slot '" + s.label + "' has an unknown type");
        else if (s.initial.type != s.type)
            c.Fail("slot '" + s.label + "' initial value is not of its type");
    }
    for (const ChannelDef &ch : p.channels) {
        if (c.Index(ch.slot, p.slots.size(), "slot", ch.label)) {
            const ValueType st = p.slots[ch.slot].type;
            // An event channel fills a bool or event slot.
            const bool match = st == ch.type ||
                (ch.type == ValueType::Event && st == ValueType::Bool);
            if (!match)
                c.Fail("channel '" + ch.label + "' is " + ValueTypeName(ch.type) +
                       " but its slot is " + ValueTypeName(st));
        }
        if (ch.defaultValue.type != ch.type)
            c.Fail("channel '" + ch.label + "' default is not of its type");
    }
    for (ValueType w : p.wires)
        if (uint8_t(w) >= kValueTypeCount)
            c.Fail("a wire has an unknown type");
    for (const OpDef &op : p.ops) {
        c.Index(op.opName, p.opNames.size(), "op name", op.label);
        if (op.firstWire > p.wires.size())
            c.Fail("op '" + op.label + "' wires are outside the wire table");
        if (op.firstState > p.opStateWords)
            c.Fail("op '" + op.label + "' state is outside the state words");
        for (const Ref &r : op.inputs)
            c.RefAny(r, "input", op.label);
    }
    for (const SlotWriteDef &w : p.slotWrites) {
        if (!c.Index(w.slot, p.slots.size(), "slot", "slot write"))
            continue;
        c.RefIs(w.source, p.slots[w.slot].type, "source",
                "write to slot '" + p.slots[w.slot].label + "'", false);
    }
    for (size_t m = 0; m < p.machines.size(); ++m) {
        const MachineDef &mc = p.machines[m];
        c.Index(mc.parentState, p.states.size(), "parent state", mc.label, true);
        if (mc.parentState != kNone && mc.parentState < p.states.size() &&
            p.states[mc.parentState].childMachine != m)
            c.Fail("machine '" + mc.label + "' and its parent state disagree");
        bool initialIsChild = false;
        for (uint32_t s : mc.states) {
            if (!c.Index(s, p.states.size(), "state", mc.label))
                continue;
            if (p.states[s].machine != m)
                c.Fail("state '" + p.states[s].label + "' is listed by machine '" +
                       mc.label + "' but names another");
            initialIsChild |= s == mc.initialState;
        }
        if (!initialIsChild)
            c.Fail("machine '" + mc.label + "' initial state is not its child");
        if (mc.maxTransitionsPerTick == 0)
            c.Fail("machine '" + mc.label + "' allows no transitions");
        else if (mc.maxTransitionsPerTick > kMaxTransitionsPerTick)
            c.Fail("machine '" + mc.label + "' allows " +
                   std::to_string(mc.maxTransitionsPerTick) +
                   " transitions per tick, the limit is " +
                   std::to_string(kMaxTransitionsPerTick));
    }
    std::vector<uint8_t> reachable;
    c.Nesting(&reachable);
    for (size_t s = 0; s < p.states.size(); ++s) {
        const StateDef &st = p.states[s];
        if (!c.Index(st.machine, p.machines.size(), "machine", st.label))
            continue;
        c.Index(st.childMachine, p.machines.size(), "child machine", st.label, true);
        if (st.childMachine != kNone && st.childMachine < p.machines.size() &&
            p.machines[st.childMachine].parentState != s)
            c.Fail("state '" + st.label + "' and its child machine disagree");
        for (const auto *list : {&st.onEnter, &st.onUpdate, &st.onExit})
            for (uint32_t o : *list)
                if (c.Index(o, p.outputs.size(), "output", st.label) &&
                    p.outputs[o].always)
                    c.Fail("output '" + p.outputs[o].label +
                           "' is named by state '" + st.label +
                           "' but marked always");
        for (uint32_t t : st.transitions) {
            if (!c.Index(t, p.transitions.size(), "transition", st.label))
                continue;
            const uint32_t to = p.transitions[t].to;
            if (to < p.states.size() && p.states[to].machine != st.machine)
                c.Fail("transition '" + p.transitions[t].label +
                       "' leaves its state machine");
        }
    }
    for (const TransitionDef &t : p.transitions) {
        c.Index(t.to, p.states.size(), "target state", t.label);
        c.RefIs(t.guard, ValueType::Bool, "guard", t.label, true);
        if (!t.inertializers.empty() && t.mode != BlendMode::Inertialize)
            c.Fail("transition '" + t.label + "' names inertializers but its "
                   "blend mode is not inertialize");
        for (size_t k = 0; k < t.inertializers.size(); ++k) {
            c.Index(t.inertializers[k], p.inertializers.size(), "inertializer",
                    t.label);
            if (k > 0 && t.inertializers[k] <= t.inertializers[k - 1])
                c.Fail("transition '" + t.label +
                       "' inertializers are not ascending and distinct");
        }
    }
    for (const InertializeDef &i : p.inertializers) {
        if (i.triggerInput == kNone || i.durationInput == kNone)
            c.Fail("inertializer '" + i.label +
                   "' needs a trigger and a duration input");
        if (i.triggerHostKind != kHostKindInt)
            c.Fail("inertializer '" + i.label + "' trigger input is of kind " +
                   Checker::Kind(i.triggerHostKind) + "; it must be int");
        if (!IsScalarFloatHostKind(i.durationHostKind))
            c.Fail("inertializer '" + i.label + "' duration input is of kind " +
                   Checker::Kind(i.durationHostKind) +
                   "; it must be double or float");
    }
    for (const OutputDef &o : p.outputs) {
        switch (o.kind) {
        case OutputKind::RigBinding: {
            ValueType t;
            if (o.source.kind == RefKind::None)
                c.Fail("rig binding '" + o.label + "' has no source");
            else if (c.RefType(o.source, &t, "source", o.label) &&
                     !CanWriteHostKind(t, o.hostKind))
                c.Fail("rig binding '" + o.label + "' source is " +
                       ValueTypeName(t) + ", which cannot be written to a "
                       "rig input of kind " + Checker::Kind(o.hostKind));
            c.RefIs(o.weight, ValueType::Float, "weight", o.label, true);
            if (o.rigInput == kNone)
                c.Fail("rig binding '" + o.label + "' has no target");
            break;
        }
        case OutputKind::LayerDrive:
            c.RefIs(o.source, ValueType::Float, "source", o.label, true);
            if (o.rigInput == kNone && o.clipTimeInput == kNone)
                c.Fail("layer drive '" + o.label + "' has no layer");
            if (o.rigInput != kNone && !IsScalarFloatHostKind(o.hostKind))
                c.Fail("layer drive '" + o.label + "' drives a rig input of "
                       "kind " + Checker::Kind(o.hostKind) +
                       "; a layer weight must be double or float");
            break;
        case OutputKind::Event:
            c.RefIs(o.trigger, ValueType::Bool, "trigger", o.label, false);
            for (uint32_t s : o.payloadSlots)
                c.Index(s, p.slots.size(), "payload slot", o.label);
            break;
        case OutputKind::Locomotion: {
            ValueType t;
            if (o.move.kind == RefKind::None)
                c.Fail("locomotion '" + o.label + "' has no move source");
            else if (c.RefType(o.move, &t, "move", o.label) &&
                     t != ValueType::Float2 && t != ValueType::Float3)
                c.Fail("locomotion '" + o.label + "' move must be float2 or float3");
            // The root takes a velocity, a Float3.
            if (o.rootInput != kNone &&
                !CanWriteHostKind(ValueType::Float3, o.rootHostKind))
                c.Fail("locomotion '" + o.label + "' root input is of kind " +
                       Checker::Kind(o.rootHostKind) +
                       "; it must be vec3d, vec3f or matrix4d");
            break;
        }
        default:
            c.Fail("output '" + o.label + "' has an unknown kind");
        }
        c.Clip(o);
    }
    c.SharedRigInputs();
    c.Robot();
    for (const TapDef &t : p.taps) {
        c.Index(t.slot, p.slots.size(), "slot", t.label);
        if (t.rigOpOutput == kNone)
            c.Fail("tap '" + t.label + "' names no rig op output");
    }
    for (const SensorDef &s : p.sensors) {
        c.Index(s.resultSlot, p.slots.size(), "result slot", s.label);
        if (s.periodTicks == 0)
            c.Fail("sensor '" + s.label + "' has a zero period");
    }
    for (const GoalDef &g : p.goals) {
        c.RefIs(g.score, ValueType::Float, "score", g.label, false);
        if (c.Index(g.enterState, p.states.size(), "enter state", g.label) &&
            p.states[g.enterState].machine < p.machines.size() &&
            !reachable[p.states[g.enterState].machine])
            c.Fail("goal '" + g.label + "' enters state '" +
                   p.states[g.enterState].label +
                   "', whose machine the entry machine does not reach");
    }
    return c.ok;
}

uint64_t
HashRigTable(const RigTable &table)
{
    uint64_t h = 0xcbf29ce484222325ull;
    auto byte = [&h](uint8_t b) { h = (h ^ b) * 0x100000001b3ull; };
    auto u64 = [&byte](uint64_t v) { for (int i = 0; i < 8; ++i) byte(uint8_t(v >> (8 * i))); };
    auto text = [&byte](const std::string &s) { for (char ch : s) byte(uint8_t(ch)); byte(0); };
    u64(table.inputs.size());
    for (const RigTable::Input &in : table.inputs) {
        text(in.name);
        byte(in.hostKind);
    }
    u64(table.opOutputs.size());
    for (const std::string &o : table.opOutputs)
        text(o);
    return h ? h : 1;
}

bool
CheckRigPin(const Program &program, const RigTable *table,
            uint32_t rigexecFormatVersion, uint32_t registryAbiVersion,
            std::string *error)
{
    auto fail = [error](const std::string &what) {
        if (error)
            *error = what + "; recompile the brain against this rig (brainc)";
        return false;
    };
    const RigPin &pin = program.rig;
    if (!table) {
        if (pin.tableHash != 0)
            return fail("the brain was compiled against a rig but none is bound");
        return true;
    }
    if (pin.rigexecFormatVersion != rigexecFormatVersion)
        return fail("the brain was compiled for .rigexec format " +
                    std::to_string(pin.rigexecFormatVersion) + ", this rig is " +
                    std::to_string(rigexecFormatVersion));
    if (pin.registryAbiVersion != registryAbiVersion)
        return fail("the brain was compiled for op registry ABI " +
                    std::to_string(pin.registryAbiVersion) + ", this host has " +
                    std::to_string(registryAbiVersion));
    if (pin.tableHash != HashRigTable(*table))
        return fail("the rig's input and op output tables differ from the ones "
                    "the brain was compiled against");
    return true;
}

} // namespace brain
