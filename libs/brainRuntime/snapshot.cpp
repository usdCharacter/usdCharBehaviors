#include "brainRuntime/impl.h"

#include <algorithm>
#include <cstring>

/// Snapshot layout (all little-endian, written field by field):
///   u32 magic, u32 layout version, u64 program hash,
///   the fields of detail::State in declaration order,
///   u64 FNV-1a of every byte before it.
/// The program hash covers the table sizes, opStateWords, the tick rate,
/// the instance seed, slot types, output kinds, rig targets, and the
/// FNV-1a 64 of the program's .brainexec bytes (its whole content, labels
/// included), so bytes from another program or seed are refused even when
/// the tables have the same shape; the trailing hash refuses truncated or
/// damaged bytes. Layout version 2 added the content hash; version 3 the
/// layer fade step and level, the event window flag and the source
/// enables; version 4 the clip position of every output, the sync group
/// phases and the inertializer pulses; version 5 the SetHeld flags of
/// every target. The recording buffer, the recording flag, upstream links and
/// the rig resets a Restore leaves pending are not instance state and are
/// not in a snapshot.
///
/// Sizes: every count below is bounded by the limits of program.h, and a
/// drag- or hold-only target costs more memory than snapshot bytes, so the size of
/// a snapshot fits a 32-bit size_t whenever the instance itself does.

namespace brain {

using namespace detail;

namespace {

constexpr uint32_t kMagic = 0x4e535242u; // "BRSN"
constexpr uint32_t kLayoutVersion = 5;
constexpr uint64_t kFnvBasis = 0xcbf29ce484222325ull;
constexpr uint64_t kFnvPrime = 0x100000001b3ull;

uint32_t
Bits(float v)
{
    uint32_t u;
    std::memcpy(&u, &v, sizeof(u));
    return u;
}

float
FromBits(uint32_t u)
{
    float v;
    std::memcpy(&v, &u, sizeof(v));
    return v;
}

/// Counts always; stores only when it has a buffer.
struct Writer {
    uint8_t *out = nullptr;
    size_t size = 0;
    uint64_t hash = kFnvBasis;

    void U8(uint8_t b)
    {
        if (out)
            out[size] = b;
        hash = (hash ^ b) * kFnvPrime;
        ++size;
    }
    void U32(uint32_t v)
    {
        for (int k = 0; k < 4; ++k)
            U8(uint8_t(v >> (8 * k)));
    }
    void U64(uint64_t v)
    {
        for (int k = 0; k < 8; ++k)
            U8(uint8_t(v >> (8 * k)));
    }
    void F32(float v) { U32(Bits(v)); }
    void Val(const Value &v)
    {
        U8(uint8_t(v.type));
        U32(uint32_t(v.i));
        for (int k = 0; k < 4; ++k)
            F32(v.f[k]);
    }
};

struct Reader {
    const uint8_t *in = nullptr;
    size_t size = 0;
    size_t at = 0;
    bool ok = true;

    uint8_t U8()
    {
        if (at >= size) {
            ok = false;
            return 0;
        }
        return in[at++];
    }
    uint32_t U32()
    {
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k)
            v |= uint32_t(U8()) << (8 * k);
        return v;
    }
    uint64_t U64()
    {
        uint64_t v = 0;
        for (int k = 0; k < 8; ++k)
            v |= uint64_t(U8()) << (8 * k);
        return v;
    }
    float F32() { return FromBits(U32()); }
    bool Flag()
    {
        const uint8_t b = U8();
        if (b > 1)
            ok = false;
        return b != 0;
    }
    Value Val()
    {
        Value v;
        const uint8_t type = U8();
        if (type >= kValueTypeCount)
            ok = false;
        else
            v.type = ValueType(type);
        v.i = int32_t(U32());
        for (int k = 0; k < 4; ++k)
            v.f[k] = F32();
        return v;
    }
    /// A value that must be of \p type.
    Value Val(ValueType type)
    {
        const Value v = Val();
        if (v.type != type)
            ok = false;
        return v;
    }
};

void
WriteTarget(Writer &w, const TargetState &t)
{
    w.U32(t.rigInput);
    w.U8(t.hostKind);
    w.U8(t.hasLast);
    w.Val(t.last);
    w.U8(t.dragMode);
    w.Val(t.dragValue);
    w.U32(t.releaseK);
    w.U8(t.pending);
    w.U8(t.pendingHeld);
    w.Val(t.pendingValue);
    w.U8(t.hostHeld);
    w.U8(t.hostHeldPending);
    w.U8(t.hostHeldNext);
}

void
ReadTarget(Reader &r, TargetState &t)
{
    t.rigInput = r.U32();
    t.hostKind = r.U8();
    t.hasLast = r.Flag();
    t.last = r.Val();
    t.dragMode = r.U8();
    if (t.dragMode > kDragReleasing)
        r.ok = false;
    t.dragValue = r.Val();
    t.releaseK = r.U32();
    t.pending = r.Flag();
    t.pendingHeld = r.Flag();
    t.pendingValue = r.Val();
    t.hostHeld = r.Flag();
    t.hostHeldPending = r.Flag();
    t.hostHeldNext = r.Flag();
    // Every value the input may be sent must fit its kind.
    if ((t.hasLast && !CanWriteHostKind(t.last.type, t.hostKind)) ||
        (t.dragMode != kDragNone &&
         !CanWriteHostKind(t.dragValue.type, t.hostKind)) ||
        (t.pending && t.pendingHeld &&
         !CanWriteHostKind(t.pendingValue.type, t.hostKind)))
        r.ok = false;
}

void
WriteState(Writer &w, const State &st)
{
    w.U64(st.tick);
    for (size_t s = 0; s < st.slots.size(); ++s) {
        w.Val(st.slots[s]);
        w.U64(st.meta[s].tick);
        w.F32(st.meta[s].confidence);
        w.U32(st.meta[s].source);
    }
    for (uint32_t word : st.opState)
        w.U32(word);
    w.U32(st.currentGoal);
    w.U32(st.ticksSinceSwitch);
    for (const MachineState &ms : st.machines) {
        w.U32(ms.active);
        w.U32(ms.last);
        w.U32(ms.ticksInState);
        w.U8(ms.blend.active);
        w.U32(ms.blend.from);
        w.U32(ms.blend.elapsed);
        w.U32(ms.blend.ticks);
        w.U8(ms.blend.curve);
        w.U8(ms.blend.interruptible);
    }
    w.U32(uint32_t(st.fired.size()));
    for (uint32_t t : st.fired)
        w.U32(t);
    for (const OutputState &os : st.outputs) {
        w.U8(os.smoothOn);
        for (int k = 0; k < 4; ++k)
            w.F32(os.smoothValue[k]);
        for (int k = 0; k < 4; ++k)
            w.F32(os.smoothVel[k]);
        w.U8(os.held);
        w.U8(os.hasLast);
        w.Val(os.lastValue);
        w.F32(os.influence);
        w.U8(os.writing);
        w.U32(os.fadeStep);
        w.F32(os.level);
        for (int k = 0; k < 3; ++k)
            w.F32(os.velocity[k]);
        w.U8(os.prevTrigger);
        w.U64(os.lastFire);
        w.U8(os.open);
        w.U8(os.clipPlaying);
        w.U64(os.clipPos);
    }
    for (const TargetState &t : st.targets)
        WriteTarget(w, t);
    w.U32(uint32_t(st.extraTargets.size()));
    for (const TargetState &t : st.extraTargets)
        WriteTarget(w, t);
    for (uint8_t enabled : st.sourceEnabled)
        w.U8(enabled);
    for (size_t k = 0; k < st.pushSet.size(); ++k) {
        w.U8(st.pushSet[k]);
        if (st.pushSet[k])
            w.Val(st.pushValue[k]);
    }
    for (const TapState &ts : st.taps) {
        w.U32(ts.fed);
        w.Val(ts.acc);
    }
    for (const SensorState &ss : st.sensors) {
        w.U8(ss.hasAnswer);
        w.Val(ss.answer);
        w.F32(ss.confidence);
        w.U8(ss.hasInjected);
        w.Val(ss.injected);
        w.F32(ss.injectedConfidence);
    }
    for (const SyncState &g : st.sync) {
        w.U64(g.phase);
        w.U8(g.playing);
    }
    for (const InertState &is : st.inert) {
        w.U32(is.pulse);
        w.U32(is.holdLeft);
        w.U32(is.ticks);
    }
}

// The encoded size of each part of the layout above, as WriteState
// writes it. GetSnapshotMaxSize adds them up; brainRuntimeRollback and
// brainE2ERandom check the sum against real snapshots.
constexpr size_t kValueSize = 1 + 4 + 4 * 4;                   // Val
constexpr size_t kFrameSize = 4 + 4 + 8 + 8;                   // magic .. trailing hash
constexpr size_t kSlotSize = kValueSize + 8 + 4 + 4;           // value, meta
constexpr size_t kMachineSize = 4 + 4 + 4 + 1 + 4 + 4 + 4 + 1 + 1;
constexpr size_t kOutputSize =
    1 + 16 + 16 + 1 + 1 + kValueSize + 4 + 1 + 4 + 4 + 12 + 1 + 8 + 1 + 1 + 8;
constexpr size_t kTargetSize = 4 + 1 + 1 + kValueSize + 1 + kValueSize + 4 + 1 +
                               1 + kValueSize + 3;             // WriteTarget
constexpr size_t kTapSize = 4 + kValueSize;
constexpr size_t kSensorSize = 1 + kValueSize + 4 + 1 + kValueSize + 4;
constexpr size_t kSyncSize = 8 + 1;
constexpr size_t kInertSize = 4 + 4 + 4;

/// a + b * c, saturating at SIZE_MAX.
size_t
AddMul(size_t a, size_t b, size_t c)
{
    const size_t max = ~size_t(0);
    if (b != 0 && c > (max - a) / b)
        return max;
    return a + b * c;
}

} // namespace

size_t
Brain::Impl::SnapshotMaxSize(size_t dragOnlyInputs) const
{
    const Program &p = *program;
    size_t inChannels = 0;
    for (const ChannelDef &ch : p.channels)
        if (ch.direction == ChannelDirection::In)
            ++inChannels;
    const size_t sources = p.sources.size();
    size_t n = kFrameSize + 8;                                   // tick
    n = AddMul(n, p.slots.size(), kSlotSize);
    n = AddMul(n, p.opStateWords, 4);
    n = AddMul(n, 1, 4 + 4);                                     // goal, switch
    n = AddMul(n, p.machines.size(), kMachineSize);
    n = AddMul(n, 1 + firedMax, 4);                              // fired
    n = AddMul(n, p.outputs.size(), kOutputSize);
    n = AddMul(n, state.targets.size(), kTargetSize);
    n = AddMul(n, 1, 4);                                         // extra count
    n = AddMul(n, dragOnlyInputs, kTargetSize);
    n = AddMul(n, sources, 1);                                   // enables
    n = AddMul(n, state.pushSet.size(), 1);                      // push flags
    if (sources != 0 && inChannels > ~size_t(0) / sources)
        return ~size_t(0);
    n = AddMul(n, inChannels * sources, kValueSize);             // pushes
    n = AddMul(n, p.taps.size(), kTapSize);
    n = AddMul(n, p.sensors.size(), kSensorSize);
    n = AddMul(n, state.sync.size(), kSyncSize);
    n = AddMul(n, p.inertializers.size(), kInertSize);
    return n;
}

size_t
Brain::Impl::Snapshot(uint8_t *out, size_t cap) const
{
    // Two passes: the size first, so nothing is written into a buffer
    // that is too small.
    for (int pass = 0; pass < 2; ++pass) {
        Writer w;
        w.out = pass ? out : nullptr;
        w.U32(kMagic);
        w.U32(kLayoutVersion);
        w.U64(shapeHash);
        WriteState(w, state);
        w.U64(w.hash);
        if (pass || !out || cap < w.size)
            return w.size;
    }
    return 0;
}

bool
Brain::Impl::Restore(const uint8_t *in, size_t size)
{
    const Program &p = *program;
    if (!in || size < 24)
        return false;
    uint64_t hash = kFnvBasis;
    for (size_t k = 0; k < size - 8; ++k)
        hash = (hash ^ in[k]) * kFnvPrime;
    Reader tail;
    tail.in = in + size - 8;
    tail.size = 8;
    if (tail.U64() != hash)
        return false;

    Reader r;
    r.in = in;
    r.size = size - 8;
    if (r.U32() != kMagic || r.U32() != kLayoutVersion || r.U64() != shapeHash)
        return false;

    // Decoded into a copy; the instance changes only if all of it holds.
    State st;
    st.tick = r.U64();
    st.slots.resize(p.slots.size());
    st.meta.resize(p.slots.size());
    for (size_t s = 0; s < p.slots.size(); ++s) {
        st.slots[s] = r.Val(p.slots[s].type);
        st.meta[s].tick = r.U64();
        st.meta[s].confidence = r.F32();
        st.meta[s].source = r.U32();
        if (st.meta[s].tick > st.tick)
            r.ok = false;
    }
    st.opState.resize(p.opStateWords);
    for (uint32_t &word : st.opState)
        word = r.U32();
    st.currentGoal = r.U32();
    if (st.currentGoal != kNone && st.currentGoal >= p.goals.size())
        r.ok = false;
    st.ticksSinceSwitch = r.U32();
    st.machines.resize(p.machines.size());
    for (size_t m = 0; m < p.machines.size(); ++m) {
        MachineState &ms = st.machines[m];
        auto inMachine = [&](uint32_t s) {
            return s < p.states.size() && p.states[s].machine == m;
        };
        ms.active = r.U32();
        ms.last = r.U32();
        ms.ticksInState = r.U32();
        ms.blend.active = r.Flag();
        ms.blend.from = r.U32();
        ms.blend.elapsed = r.U32();
        ms.blend.ticks = r.U32();
        ms.blend.curve = r.U8();
        ms.blend.interruptible = r.Flag();
        if ((ms.active != kNone && !inMachine(ms.active)) ||
            (ms.last != kNone && !inMachine(ms.last)) ||
            (ms.active != kNone && ms.last != ms.active) ||
            ms.blend.curve > uint8_t(BlendCurve::EaseOut))
            r.ok = false;
        if (ms.blend.active &&
            (ms.active == kNone || !inMachine(ms.blend.from) ||
             ms.blend.ticks == 0 || ms.blend.elapsed >= ms.blend.ticks))
            r.ok = false;
    }
    // What the walks of a tick rely on: only the machines the entry
    // machine reaches ever run, the entry machine is always active, and a
    // nested machine is active exactly while its parent state is.
    for (size_t m = 0; m < p.machines.size(); ++m) {
        const MachineState &ms = st.machines[m];
        if (!machineReached[m]) {
            if (ms.active != kNone || ms.last != kNone)
                r.ok = false;
            continue;
        }
        const uint32_t parent = p.machines[m].parentState;
        const bool expect =
            m == p.entryMachine ||
            (parent != kNone && st.machines[p.states[parent].machine].active == parent);
        if ((ms.active != kNone) != expect)
            r.ok = false;
    }
    const uint32_t firedCount = r.U32();
    if (firedCount > firedMax || firedCount > r.size / 4)
        r.ok = false;
    if (!r.ok)
        return false;
    st.fired.reserve(firedMax);
    for (uint32_t k = 0; k < firedCount; ++k) {
        const uint32_t t = r.U32();
        if (t >= p.transitions.size())
            r.ok = false;
        st.fired.push_back(t);
    }
    st.outputs.resize(p.outputs.size());
    for (size_t o = 0; o < p.outputs.size(); ++o) {
        OutputState &os = st.outputs[o];
        os.smoothOn = r.Flag();
        for (int k = 0; k < 4; ++k)
            os.smoothValue[k] = r.F32();
        for (int k = 0; k < 4; ++k)
            os.smoothVel[k] = r.F32();
        os.held = r.Flag();
        os.hasLast = r.Flag();
        os.lastValue = r.Val();
        os.influence = r.F32();
        os.writing = r.Flag();
        os.fadeStep = r.U32();
        os.level = r.F32();
        for (int k = 0; k < 3; ++k)
            os.velocity[k] = r.F32();
        os.prevTrigger = r.Flag();
        os.lastFire = r.U64();
        os.open = r.Flag();
        os.clipPlaying = r.Flag();
        os.clipPos = r.U64();
        // A clip plays only while its drive writes, inside its cycle
        // (Once: up to its length); nothing else has a clip position.
        {
            const uint64_t length = clipLength[o];
            const bool once = p.outputs[o].loop == LoopMode::Once;
            const uint64_t cycle =
                p.outputs[o].loop == LoopMode::PingPong ? 2 * length : length;
            if (os.clipPlaying
                    ? !length || !os.writing ||
                          (once ? os.clipPos > length : os.clipPos >= cycle)
                    : os.clipPos != 0)
                r.ok = false;
        }
        if (os.fadeStep > p.outputs[o].fadeTicks || os.lastFire > st.tick)
            r.ok = false;
        // An open window is an event's, opened and not yet due to close.
        if (os.open &&
            (p.outputs[o].kind != OutputKind::Event || os.lastFire == 0 ||
             st.tick - os.lastFire >= p.outputs[o].windowTicks))
            r.ok = false;
        // A binding's last value is of its source's type.
        if (os.hasLast &&
            (p.outputs[o].kind != OutputKind::RigBinding ||
             os.lastValue.type != Resolve(p.outputs[o].source).type))
            r.ok = false;
    }
    st.targets.resize(state.targets.size());
    for (size_t t = 0; t < st.targets.size(); ++t) {
        ReadTarget(r, st.targets[t]);
        if (st.targets[t].rigInput != state.targets[t].rigInput ||
            st.targets[t].hostKind != state.targets[t].hostKind)
            r.ok = false;
    }
    const uint32_t extraCount = r.U32();
    if (extraCount > r.size)
        r.ok = false;
    if (!r.ok)
        return false;
    st.extraTargets.resize(extraCount);
    for (uint32_t t = 0; t < extraCount; ++t) {
        TargetState &target = st.extraTargets[t];
        ReadTarget(r, target);
        // Sorted, unique, and not one of the program's own targets.
        if (target.rigInput == kNone ||
            (t > 0 && target.rigInput <= st.extraTargets[t - 1].rigInput))
            r.ok = false;
        for (const TargetState &own : st.targets)
            if (own.rigInput == target.rigInput)
                r.ok = false;
        if (!r.ok)
            return false;
    }
    const size_t sourceCount = p.sources.size();
    st.sourceEnabled.resize(sourceCount);
    for (uint8_t &enabled : st.sourceEnabled)
        enabled = r.Flag();
    // The size Create checked.
    st.pushSet.resize(state.pushSet.size());
    st.pushValue.resize(st.pushSet.size());
    for (size_t k = 0; k < st.pushSet.size(); ++k) {
        st.pushSet[k] = r.Flag();
        if (!st.pushSet[k])
            continue;
        st.pushValue[k] = r.Val(p.channels[k / sourceCount].type);
        // A disabled source has nothing pending.
        if (!st.sourceEnabled[k % sourceCount])
            r.ok = false;
    }
    st.taps.resize(p.taps.size());
    for (size_t t = 0; t < p.taps.size(); ++t) {
        st.taps[t].fed = r.U32();
        st.taps[t].acc = r.Val();
        if (st.taps[t].fed && st.taps[t].acc.type != p.slots[p.taps[t].slot].type)
            r.ok = false;
    }
    st.sensors.resize(p.sensors.size());
    for (size_t s = 0; s < p.sensors.size(); ++s) {
        SensorState &ss = st.sensors[s];
        const ValueType type = p.slots[p.sensors[s].resultSlot].type;
        ss.hasAnswer = r.Flag();
        ss.answer = r.Val();
        ss.confidence = r.F32();
        ss.hasInjected = r.Flag();
        ss.injected = r.Val();
        ss.injectedConfidence = r.F32();
        if ((ss.hasAnswer && ss.answer.type != type) ||
            (ss.hasInjected && ss.injected.type != type))
            r.ok = false;
    }
    st.sync.resize(state.sync.size());
    for (SyncState &g : st.sync) {
        g.phase = r.U64();
        g.playing = r.Flag();
        if (!g.playing && g.phase != 0)
            r.ok = false;
    }
    st.inert.resize(p.inertializers.size());
    for (InertState &is : st.inert) {
        is.pulse = r.U32();
        is.holdLeft = r.U32();
        is.ticks = r.U32();
        // A hold is a pulse's, and lasts its blend ticks, at least one.
        if (is.pulse > 0x7fffffffu ||
            is.holdLeft > (is.ticks ? is.ticks : 1) ||
            (is.pulse == 0 && (is.holdLeft != 0 || is.ticks != 0)))
            r.ok = false;
    }
    if (!r.ok || r.at != r.size)
        return false;

    // The host still holds every input the state being left had set.
    // Those the restored state has not set are queued for a reset; the
    // ones it has set are rewritten by the next tick anyway.
    auto restoredHas = [&st](uint32_t input) {
        auto it = std::lower_bound(
            st.extraTargets.begin(), st.extraTargets.end(), input,
            [](const TargetState &t, uint32_t i) { return t.rigInput < i; });
        return it != st.extraTargets.end() && it->rigInput == input && it->hasLast;
    };
    for (size_t t = 0; t < state.targets.size(); ++t)
        if (state.targets[t].hasLast && !st.targets[t].hasLast)
            pendingResets.push_back(state.targets[t].rigInput);
    for (const TargetState &t : state.extraTargets)
        if (t.hasLast && !restoredHas(t.rigInput))
            pendingResets.push_back(t.rigInput);
    std::sort(pendingResets.begin(), pendingResets.end());
    pendingResets.erase(std::unique(pendingResets.begin(), pendingResets.end()),
                        pendingResets.end());

    state = std::move(st);
    return true;
}

} // namespace brain
