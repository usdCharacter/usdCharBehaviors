#include "brainRuntime/runtime.h"

#include "brainBinary/binary.h"
#include "brainRuntime/impl.h"

#include <algorithm>
#include <limits>
#include <new>
#include <stdexcept>

namespace brain {

using namespace detail;

namespace {

const Value kZeroValue;

bool
Fail(std::string *error, const std::string &what)
{
    if (error)
        *error = what;
    return false;
}

bool
RefTypeOf(const Program &p, const Ref &r, ValueType *type)
{
    switch (r.kind) {
    case RefKind::Const: *type = r.constant.type; return true;
    case RefKind::Slot: *type = p.slots[r.index].type; return true;
    case RefKind::Wire: *type = p.wires[r.index]; return true;
    default: return false;
    }
}

/// a * b in size_t; false when the product does not fit, so a table is
/// never sized from a wrapped number on a 32-bit size_t.
bool
MulSize(size_t a, size_t b, size_t *out)
{
    if (b != 0 && a > std::numeric_limits<size_t>::max() / b)
        return false;
    *out = a * b;
    return true;
}

} // namespace

Brain::Brain(_FactoryTag) {}
Brain::~Brain() = default;

std::unique_ptr<Brain>
Brain::Create(std::shared_ptr<const Program> program, Host *host,
              std::string *error)
{
    const uint64_t seed = program ? program->seed : 0;
    return Create(std::move(program), host, seed, error);
}

std::unique_ptr<Brain>
Brain::Create(std::shared_ptr<const Program> program, Host *host,
              uint64_t seed, std::string *error)
{
    if (!program) {
        Fail(error, "no program");
        return nullptr;
    }
    std::unique_ptr<Brain> brain = std::make_unique<Brain>(_FactoryTag(0));
    brain->_impl = std::make_unique<Impl>();
    Impl &impl = *brain->_impl;
    impl.program = std::move(program);
    impl.host = host;
    impl.seed = seed;
    try {
        if (!impl.Build(error))
            return nullptr;
    } catch (const std::bad_alloc &) {
        Fail(error, "not enough memory for an instance of this program");
        return nullptr;
    } catch (const std::length_error &) {
        Fail(error, "the program's tables are too large for this platform");
        return nullptr;
    }
    return brain;
}

bool
Brain::Impl::Build(std::string *error)
{
    const Program &p = *program;
    if (!ValidateProgram(p, error))
        return false;
    dt = float(1.0 / p.tickRate);

    // The program's content, as its .brainexec bytes, for the snapshot's
    // program hash. A valid program always serializes.
    {
        std::vector<uint8_t> bytes;
        std::string why;
        if (!WriteProgram(p, &bytes, &why))
            return Fail(error, "the program cannot be serialized for its "
                               "content hash: " + why);
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint8_t b : bytes)
            h = (h ^ b) * 0x100000001b3ull;
        programHash = h;
    }

    // Ops: bind to the registry and check what ValidateProgram cannot see
    // without it (arity, types, wire and state ranges, evaluation order).
    opInfos.resize(p.ops.size());
    std::vector<uint8_t> wireWritten(p.wires.size(), 0);
    uint64_t stateWords = 0;
    for (size_t i = 0; i < p.ops.size(); ++i) {
        const OpDef &op = p.ops[i];
        const std::string &name = p.opNames[op.opName];
        const OpInfo *info = FindOp(name);
        if (!info)
            return Fail(error, "op '" + op.label + "' names '" + name +
                                   "', which the registry lacks");
        if (info->version != op.opVersion)
            return Fail(error, "op '" + op.label + "' was compiled for '" +
                                   name + "' version " +
                                   std::to_string(op.opVersion) +
                                   ", the registry has " +
                                   std::to_string(info->version));
        if (op.inputs.size() > info->inputCount)
            return Fail(error, "op '" + op.label + "' has more inputs than '" +
                                   name + "' takes");
        for (size_t k = 0; k < op.inputs.size(); ++k) {
            ValueType t;
            if (RefTypeOf(p, op.inputs[k], &t) && t != info->inputTypes[k])
                return Fail(error, "op '" + op.label + "' input " +
                                       std::to_string(k) + " is " +
                                       ValueTypeName(t) + ", '" + name +
                                       "' takes " +
                                       ValueTypeName(info->inputTypes[k]));
        }
        if (size_t(op.firstWire) + info->outputCount > p.wires.size())
            return Fail(error, "op '" + op.label +
                                   "' outputs are outside the wire table");
        for (uint8_t k = 0; k < info->outputCount; ++k)
            if (p.wires[op.firstWire + k] != info->outputTypes[k])
                return Fail(error, "op '" + op.label + "' output " +
                                       std::to_string(k) +
                                       " wire is not of the op's output type");
        if (size_t(op.firstState) + info->stateWords > p.opStateWords)
            return Fail(error, "op '" + op.label +
                                   "' state is outside the state words");
        stateWords += info->stateWords;
        opInfos[i] = info;
        if (info->breaksCycle) {
            breakOps.push_back(uint32_t(i));
            for (uint8_t k = 0; k < info->outputCount; ++k)
                wireWritten[op.firstWire + k] = 1;
        }
    }
    // Exactly what the ops use, so the state block cannot be padded.
    if (stateWords != p.opStateWords)
        return Fail(error, "the program has " + std::to_string(p.opStateWords) +
                               " op state words but its ops use " +
                               std::to_string(stateWords));
    for (size_t i = 0; i < p.ops.size(); ++i) {
        const OpDef &op = p.ops[i];
        for (const Ref &r : op.inputs)
            if (r.kind == RefKind::Wire && !wireWritten[r.index])
                return Fail(error, "op '" + op.label +
                                       "' reads a wire no earlier op writes");
        for (uint8_t k = 0; k < opInfos[i]->outputCount; ++k)
            wireWritten[op.firstWire + k] = 1;
    }

    // Machines reachable from the entry, parents before children.
    machineReached.assign(p.machines.size(), 0);
    if (p.entryMachine != kNone) {
        std::vector<uint8_t> seen(p.machines.size(), 0);
        std::vector<uint32_t> stack{p.entryMachine};
        seen[p.entryMachine] = 1;
        while (!stack.empty()) {
            const uint32_t m = stack.back();
            stack.pop_back();
            machineOrder.push_back(m);
            const MachineDef &mc = p.machines[m];
            // Reversed so siblings come off the stack in authored order.
            for (size_t k = mc.states.size(); k-- > 0;) {
                const uint32_t child = p.states[mc.states[k]].childMachine;
                if (child == kNone)
                    continue;
                if (seen[child])
                    return Fail(error, "machine '" + p.machines[child].label +
                                           "' is nested inside itself");
                seen[child] = 1;
                stack.push_back(child);
            }
        }
        machineReached = seen;
    }
    // At most kMaxMachines * kMaxTransitionsPerTick, which fits any size_t.
    firedMax = 0;
    for (uint32_t m : machineOrder)
        firedMax += p.machines[m].maxTransitionsPerTick;

    stateHold.resize(p.states.size());
    for (size_t s = 0; s < p.states.size(); ++s) {
        std::vector<uint32_t> &hold = stateHold[s];
        for (const auto *list : {&p.states[s].onEnter, &p.states[s].onUpdate})
            for (uint32_t o : *list)
                if (std::find(hold.begin(), hold.end(), o) == hold.end())
                    hold.push_back(o);
    }

    // Rig targets: every host input some output writes, by input index.
    // ValidateProgram holds that the outputs of one input are of one kind
    // and agree on its host kind, and that a clip or inertializer input
    // has one owner. `owner` is an output, or for the two inertializer
    // roles an inertializer.
    struct Use {
        uint32_t rigInput;
        uint32_t owner;
        uint8_t hostKind;
        uint8_t role;
    };
    std::vector<Use> uses;
    clipLength.assign(p.outputs.size(), 0);
    clipUnitsPerSecond = double(kClipUnitsPerTick) * p.tickRate;
    uint32_t syncGroups = 0;
    for (size_t o = 0; o < p.outputs.size(); ++o) {
        const OutputDef &od = p.outputs[o];
        const uint32_t out = uint32_t(o);
        if (od.kind == OutputKind::RigBinding ||
            (od.kind == OutputKind::LayerDrive && od.rigInput != kNone))
            uses.push_back({od.rigInput, out, od.hostKind, kRoleOutputs});
        else if (od.kind == OutputKind::Locomotion &&
                 od.mode == LocomotionMode::Procedural && od.rootInput != kNone)
            uses.push_back({od.rootInput, out, od.rootHostKind, kRoleOutputs});
        if (od.kind != OutputKind::LayerDrive || od.clipTimeInput == kNone)
            continue;
        // ValidateProgram holds the length to [half a unit, kMaxClipTicks
        // ticks], so this is 1 .. 2^52.
        clipLength[o] = uint64_t(od.clipLength * clipUnitsPerSecond + 0.5);
        uses.push_back({od.clipTimeInput, out, od.clipTimeHostKind, kRoleClipTime});
        if (od.clipWeightInput != kNone)
            uses.push_back({od.clipWeightInput, out, od.clipWeightHostKind,
                            kRoleClipWeight});
        if (od.clipParamInput != kNone)
            uses.push_back({od.clipParamInput, out, od.clipParamHostKind,
                            kRoleClipParamX});
        if (od.clipParamInputY != kNone)
            uses.push_back({od.clipParamInputY, out, od.clipParamYHostKind,
                            kRoleClipParamY});
        if (od.syncGroup != kNone && od.syncGroup >= syncGroups)
            syncGroups = od.syncGroup + 1;
    }
    for (size_t i = 0; i < p.inertializers.size(); ++i) {
        const InertializeDef &in = p.inertializers[i];
        uses.push_back({in.triggerInput, uint32_t(i), in.triggerHostKind,
                        kRoleInertTrigger});
        uses.push_back({in.durationInput, uint32_t(i), in.durationHostKind,
                        kRoleInertDuration});
    }
    // Sync group -> members, ascending.
    syncFirst.assign(size_t(syncGroups) + 1, 0);
    for (const OutputDef &od : p.outputs)
        if (od.kind == OutputKind::LayerDrive && od.clipTimeInput != kNone &&
            od.syncGroup != kNone)
            ++syncFirst[od.syncGroup + 1];
    for (size_t g = 0; g < syncGroups; ++g)
        syncFirst[g + 1] += syncFirst[g];
    syncMembers.resize(syncFirst[syncGroups]);
    {
        std::vector<uint32_t> next(syncFirst.begin(), syncFirst.end() - 1);
        for (size_t o = 0; o < p.outputs.size(); ++o) {
            const OutputDef &od = p.outputs[o];
            if (od.kind == OutputKind::LayerDrive &&
                od.clipTimeInput != kNone && od.syncGroup != kNone)
                syncMembers[next[od.syncGroup]++] = uint32_t(o);
        }
    }
    std::stable_sort(uses.begin(), uses.end(), [](const Use &a, const Use &b) {
        return a.rigInput < b.rigInput;
    });
    outputTarget.assign(p.outputs.size(), kNone);
    std::vector<TargetState> targets;
    for (const Use &u : uses) {
        if (targets.empty() || targets.back().rigInput != u.rigInput) {
            TargetState t;
            t.rigInput = u.rigInput;
            t.hostKind = u.hostKind;
            targets.push_back(t);
            targetFirst.push_back(uint32_t(targetOutputs.size()));
            targetRole.push_back(u.role);
            targetOwner.push_back(u.owner);
        }
        if (u.role == kRoleOutputs)
            outputTarget[u.owner] = uint32_t(targets.size() - 1);
        targetOutputs.push_back(u.owner);
    }
    targetFirst.push_back(uint32_t(targetOutputs.size()));

    upstream.resize(p.sources.size());

    wires.resize(p.wires.size());
    for (size_t w = 0; w < p.wires.size(); ++w)
        wires[w] = Value::Zero(p.wires[w]);
    pendingWrites.resize(p.slotWrites.size());
    activation.assign(p.outputs.size(), 0.0f);
    exitPulse.assign(p.outputs.size(), 0);
    mark.assign(p.outputs.size(), 0);
    size_t payloadMax = 0;
    for (const OutputDef &od : p.outputs)
        payloadMax = std::max(payloadMax, od.payloadSlots.size());
    payload.resize(payloadMax);

    state.targets = std::move(targets);
    shapeHash = ComputeShapeHash();
    ResetState();
    return true;
}

void
Brain::Impl::ResetState()
{
    const Program &p = *program;
    State &st = state;
    st.tick = 0;
    st.slots.resize(p.slots.size());
    st.meta.assign(p.slots.size(), SlotMeta());
    for (size_t s = 0; s < p.slots.size(); ++s)
        st.slots[s] = p.slots[s].initial;
    st.opState.assign(p.opStateWords, 0);
    st.currentGoal = kNone;
    st.ticksSinceSwitch = 0;
    st.machines.assign(p.machines.size(), MachineState());
    st.fired.clear();
    st.fired.reserve(firedMax); // a tick never grows it
    st.outputs.assign(p.outputs.size(), OutputState());
    st.extraTargets.clear();
    st.sourceEnabled.resize(p.sources.size());
    for (size_t s = 0; s < p.sources.size(); ++s)
        st.sourceEnabled[s] = p.sources[s].enabled;
    size_t pushes = 0;
    if (!MulSize(p.channels.size(), p.sources.size(), &pushes))
        throw std::length_error("push table");
    st.pushSet.assign(pushes, 0);
    st.pushValue.assign(pushes, Value());
    st.taps.assign(p.taps.size(), TapState());
    st.sensors.assign(p.sensors.size(), SensorState());
    st.sync.assign(syncFirst.size() - 1, SyncState());
    st.inert.assign(p.inertializers.size(), InertState());
    if (p.entryMachine != kNone)
        Activate(p.entryMachine, p.machines[p.entryMachine].initialState, false);
}

uint64_t
Brain::Impl::ComputeShapeHash() const
{
    const Program &p = *program;
    uint64_t h = 0xcbf29ce484222325ull;
    auto u64 = [&h](uint64_t v) {
        for (int k = 0; k < 8; ++k)
            h = (h ^ uint8_t(v >> (8 * k))) * 0x100000001b3ull;
    };
    u64(p.slots.size());
    u64(p.ops.size());
    u64(p.wires.size());
    u64(p.machines.size());
    u64(p.states.size());
    u64(p.transitions.size());
    u64(p.outputs.size());
    u64(p.taps.size());
    u64(p.sensors.size());
    u64(p.channels.size());
    u64(p.sources.size());
    u64(p.goals.size());
    u64(p.slotWrites.size());
    u64(p.inertializers.size());
    u64(syncFirst.size());
    u64(p.opStateWords);
    uint64_t rate;
    std::memcpy(&rate, &p.tickRate, sizeof(rate));
    u64(rate);
    u64(seed);
    u64(programHash);
    for (const SlotDef &s : p.slots)
        u64(uint64_t(s.type));
    for (const OutputDef &o : p.outputs)
        u64(uint64_t(o.kind));
    for (const TargetState &t : state.targets)
        u64(uint64_t(t.rigInput) << 8 | t.hostKind);
    return h;
}

const Value &
Brain::Impl::Resolve(const Ref &r) const
{
    switch (r.kind) {
    case RefKind::Const: return r.constant;
    case RefKind::Slot: return state.slots[r.index];
    case RefKind::Wire: return wires[r.index];
    default: return kZeroValue;
    }
}

namespace {

template <class Targets>
auto
FindIn(Targets &targets, uint32_t rigInput) -> decltype(targets.data())
{
    auto it = std::lower_bound(
        targets.begin(), targets.end(), rigInput,
        [](const TargetState &t, uint32_t input) { return t.rigInput < input; });
    return it != targets.end() && it->rigInput == rigInput ? &*it : nullptr;
}

} // namespace

TargetState *
Brain::Impl::FindTarget(uint32_t rigInput)
{
    if (TargetState *t = FindIn(state.targets, rigInput))
        return t;
    return FindIn(state.extraTargets, rigInput);
}

const TargetState *
Brain::Impl::FindTarget(uint32_t rigInput) const
{
    if (const TargetState *t = FindIn(state.targets, rigInput))
        return t;
    return FindIn(state.extraTargets, rigInput);
}

const Program &
Brain::GetProgram() const
{
    return *_impl->program;
}

bool
Brain::PushInput(uint32_t channel, uint32_t source, const Value &value)
{
    Impl &impl = *_impl;
    const Program &p = *impl.program;
    if (channel >= p.channels.size() || source >= p.sources.size())
        return false;
    const ChannelDef &ch = p.channels[channel];
    if (ch.direction != ChannelDirection::In ||
        !impl.state.sourceEnabled[source] || value.type != ch.type ||
        !IsFinite(value))
        return false;
    const size_t at = size_t(channel) * p.sources.size() + source;
    impl.state.pushSet[at] = 1;
    impl.state.pushValue[at] = Canon(value);
    return true;
}

bool
Brain::SetSourceEnabled(uint32_t source, bool enabled)
{
    Impl &impl = *_impl;
    State &st = impl.state;
    if (source >= st.sourceEnabled.size())
        return false;
    if ((st.sourceEnabled[source] != 0) == enabled)
        return true;
    st.sourceEnabled[source] = enabled;
    if (!enabled) {
        // What it pushed since the last tick is dropped with it.
        const size_t sourceCount = st.sourceEnabled.size();
        for (size_t at = source; at < st.pushSet.size(); at += sourceCount) {
            st.pushSet[at] = 0;
            st.pushValue[at] = Value();
        }
    }
    // Recorded as it arrives, like a tap feed: the next tick consumes it.
    if (impl.recording) {
        InputEvent e;
        e.kind = InputEvent::Kind::SourceEnabled;
        e.tick = st.tick + 1;
        e.index = source;
        e.source = enabled;
        impl.events.push_back(e);
    }
    return true;
}

bool
Brain::GetSourceEnabled(uint32_t source) const
{
    const State &st = _impl->state;
    return source < st.sourceEnabled.size() && st.sourceEnabled[source] != 0;
}

size_t
Brain::GetHeldRigInputs(uint32_t *out, size_t cap) const
{
    const State &st = _impl->state;
    size_t count = 0, i = 0, j = 0;
    while (i < st.targets.size() || j < st.extraTargets.size()) {
        const bool fromProgram =
            j == st.extraTargets.size() ||
            (i < st.targets.size() &&
             st.targets[i].rigInput < st.extraTargets[j].rigInput);
        const TargetState &t = fromProgram ? st.targets[i++] : st.extraTargets[j++];
        if (t.dragMode != kDragHeld && !t.hostHeld)
            continue;
        if (out && count < cap)
            out[count] = t.rigInput;
        ++count;
    }
    return count;
}

bool
Brain::PushDrag(uint32_t rigInput, const Value &value, bool held)
{
    Impl &impl = *_impl;
    TargetState *target = impl.FindTarget(rigInput);
    if (!held) {
        // A release carries no value of its own: the blend back starts
        // from the last held sample.
        if (!target)
            return false;
        target->pending = true;
        target->pendingHeld = false;
        target->pendingValue = Value();
        return true;
    }
    if (!ValidType(value.type) || !IsFinite(value))
        return false;
    if (!target) {
        const uint8_t kind = InferHostKind(value.type);
        if (kind == kHostKindNone || rigInput == kNone)
            return false;
        std::vector<TargetState> &extra = impl.state.extraTargets;
        auto it = std::lower_bound(
            extra.begin(), extra.end(), rigInput,
            [](const TargetState &t, uint32_t input) { return t.rigInput < input; });
        TargetState t;
        t.rigInput = rigInput;
        t.hostKind = kind;
        target = &*extra.insert(it, t);
    }
    if (target->hostKind == kHostKindNone) {
        // A hold-only input from SetHeld: the first drag names its kind.
        const uint8_t kind = InferHostKind(value.type);
        if (kind == kHostKindNone)
            return false;
        target->hostKind = kind;
    }
    if (!CanWriteHostKind(value.type, target->hostKind))
        return false;
    target->pending = true;
    target->pendingHeld = true;
    target->pendingValue = Canon(value);
    return true;
}

bool
Brain::SetHeld(uint32_t rigInput, bool held)
{
    if (rigInput == kNone)
        return false;
    Impl &impl = *_impl;
    TargetState *target = impl.FindTarget(rigInput);
    if (!target) {
        if (!held)
            return true; // nothing held it
        std::vector<TargetState> &extra = impl.state.extraTargets;
        auto it = std::lower_bound(
            extra.begin(), extra.end(), rigInput,
            [](const TargetState &t, uint32_t input) { return t.rigInput < input; });
        TargetState t;
        t.rigInput = rigInput;
        target = &*extra.insert(it, t);
    }
    target->hostHeldPending = true;
    target->hostHeldNext = held;
    return true;
}

bool
Brain::FeedTap(uint32_t tap, const Value &value)
{
    Impl &impl = *_impl;
    const Program &p = *impl.program;
    if (tap >= p.taps.size())
        return false;
    const TapDef &td = p.taps[tap];
    const ValueType type = p.slots[td.slot].type;
    if (value.type != type || !IsFinite(value))
        return false;
    const Value v = Canon(value);
    TapState &ts = impl.state.taps[tap];
    const bool floats = ValueTypeFloatCount(type) != 0;
    switch (td.reduce) {
    case TapReduce::Any:
        ts.acc = BoolLike(type, (ts.fed && ts.acc.AsBool()) || v.AsBool());
        break;
    case TapReduce::All:
        ts.acc = BoolLike(type, (!ts.fed || ts.acc.AsBool()) && v.AsBool());
        break;
    case TapReduce::Min:
        if (!ts.fed || (floats ? v.f[0] < ts.acc.f[0] : v.i < ts.acc.i))
            ts.acc = v;
        break;
    case TapReduce::Max:
        if (!ts.fed || (floats ? v.f[0] > ts.acc.f[0] : v.i > ts.acc.i))
            ts.acc = v;
        break;
    default:
        ts.acc = v;
        break;
    }
    if (ts.fed != 0xffffffffu)
        ++ts.fed;
    // Feeds are recorded as they arrive: the next tick consumes them all.
    if (impl.recording) {
        InputEvent e;
        e.kind = InputEvent::Kind::Tap;
        e.tick = impl.state.tick + 1;
        e.index = tap;
        e.confidence = td.confidence;
        e.value = v;
        impl.events.push_back(e);
    }
    return true;
}

bool
Brain::SetUpstream(uint32_t source, const Brain *mind, std::string *error)
{
    Impl &impl = *_impl;
    const Program &p = *impl.program;
    if (source >= p.sources.size())
        return Fail(error, "source index " + std::to_string(source) +
                               " is outside the source table");
    if (!p.sources[source].upstream)
        return Fail(error, "source '" + p.sources[source].label +
                               "' is not an upstream source");
    UpstreamLink link;
    if (mind) {
        const Program &mp = *mind->_impl->program;
        for (size_t c = 0; c < p.channels.size(); ++c) {
            const ChannelDef &in = p.channels[c];
            if (in.direction != ChannelDirection::In)
                continue;
            for (size_t m = 0; m < mp.channels.size(); ++m) {
                const ChannelDef &out = mp.channels[m];
                if (out.direction == ChannelDirection::Out &&
                    out.type == in.type && out.label == in.label) {
                    link.channels.emplace_back(uint32_t(c), uint32_t(m));
                    break;
                }
            }
        }
        if (link.channels.empty())
            return Fail(error, "no out channel of the upstream brain matches "
                               "an in channel by label and type");
        link.mind = mind;
    }
    impl.upstream[source] = std::move(link);
    return true;
}

void
Brain::Tick()
{
    _impl->Tick();
}

uint64_t
Brain::GetTick() const
{
    return _impl->state.tick;
}

float
Brain::GetDt() const
{
    return _impl->dt;
}

const Value &
Brain::GetSlot(uint32_t slot) const
{
    const State &st = _impl->state;
    return slot < st.slots.size() ? st.slots[slot] : kZeroValue;
}

SlotMeta
Brain::GetSlotMeta(uint32_t slot) const
{
    const State &st = _impl->state;
    return slot < st.meta.size() ? st.meta[slot] : SlotMeta();
}

bool
Brain::GetOutChannel(uint32_t channel, Value *value) const
{
    // Slots only change inside Tick, so the slot is the published value.
    const Program &p = *_impl->program;
    if (channel >= p.channels.size() ||
        p.channels[channel].direction != ChannelDirection::Out)
        return false;
    if (value) {
        const ChannelDef &ch = p.channels[channel];
        const Value &v = _impl->state.slots[ch.slot];
        // An Event channel may sit over a Bool slot.
        *value = ch.type == ValueType::Event ? Value::Event(v.AsBool()) : v;
    }
    return true;
}

uint32_t
Brain::GetActiveState(uint32_t machine) const
{
    const State &st = _impl->state;
    return machine < st.machines.size() ? st.machines[machine].active : kNone;
}

bool
Brain::IsBlending(uint32_t machine) const
{
    const State &st = _impl->state;
    return machine < st.machines.size() && st.machines[machine].blend.active;
}

const std::vector<uint32_t> &
Brain::GetFiredTransitions() const
{
    return _impl->state.fired;
}

bool
Brain::GetClipTime(uint32_t output, double *seconds) const
{
    const Impl &impl = *_impl;
    if (output >= impl.clipLength.size() || !impl.clipLength[output] ||
        !impl.state.outputs[output].clipPlaying)
        return false;
    if (seconds)
        *seconds = double(impl.ClipTimeUnits(output)) / impl.clipUnitsPerSecond;
    return true;
}

bool
Brain::GetLastRigWrite(uint32_t rigInput, Value *value) const
{
    const TargetState *t = _impl->FindTarget(rigInput);
    if (!t || !t->hasLast)
        return false;
    if (value)
        *value = t->last;
    return true;
}

size_t
Brain::Snapshot(uint8_t *out, size_t cap) const
{
    return _impl->Snapshot(out, cap);
}

uint64_t
Brain::GetSeed() const
{
    return _impl->seed;
}

size_t
Brain::GetSnapshotMaxSize(size_t dragOnlyInputs) const
{
    return _impl->SnapshotMaxSize(dragOnlyInputs);
}

bool
Brain::Restore(const uint8_t *in, size_t size)
{
    return _impl->Restore(in, size);
}

const std::vector<uint32_t> &
Brain::GetPendingRigResets() const
{
    return _impl->pendingResets;
}

void
Brain::SetRecording(bool on)
{
    _impl->recording = on;
}

const std::vector<InputEvent> &
Brain::GetRecording() const
{
    return _impl->events;
}

void
Brain::ClearRecording()
{
    _impl->events.clear();
}

void
Brain::ReplayNextTick(const std::vector<InputEvent> &events)
{
    Impl &impl = *_impl;
    const Program &p = *impl.program;
    const uint64_t next = impl.state.tick + 1;
    for (const InputEvent &e : events) {
        if (e.tick != next)
            continue;
        switch (e.kind) {
        case InputEvent::Kind::SourceEnabled:
            SetSourceEnabled(e.index, e.source != 0);
            break;
        case InputEvent::Kind::Input:
            PushInput(e.index, e.source, e.value);
            break;
        case InputEvent::Kind::Drag:
            PushDrag(e.index, e.value, e.source != 0);
            break;
        case InputEvent::Kind::Held:
            SetHeld(e.index, e.source != 0);
            break;
        case InputEvent::Kind::Tap:
            FeedTap(e.index, e.value);
            break;
        case InputEvent::Kind::SensorAnswer:
            // Taken in place of the host's answer when the tick queries.
            if (e.index < p.sensors.size() &&
                e.value.type == p.slots[p.sensors[e.index].resultSlot].type &&
                IsFinite(e.value) && std::isfinite(e.confidence)) {
                SensorState &ss = impl.state.sensors[e.index];
                ss.hasInjected = true;
                ss.injected = Canon(e.value);
                ss.injectedConfidence = e.confidence;
            }
            break;
        }
    }
}

} // namespace brain
