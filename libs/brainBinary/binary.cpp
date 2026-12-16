#include "brainBinary/binary.h"

#include "brainBinary/binaryInternal.h"

#include <array>
#include <cstring>
#include <limits>
#include <utility>

namespace brain {
namespace {

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4,
              ".brainexec stores IEEE 754 binary32 floats");
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8,
              ".brainexec stores IEEE 754 binary64 doubles");

using internal::kChecksumSize;
using internal::kHeaderSize;
using internal::kMagic;
using internal::kMagicSize;
using internal::kMinImageSize;
using internal::kSizeOffset;
using internal::kVersionOffset;
using internal::UpgradeStep;

bool UpgradeV1ToV2(const std::vector<uint8_t> &payload,
                   std::vector<uint8_t> *upgraded, std::string *error);

/// The upgrader table: one step per format version older than
/// kBrainFormatVersion. A version 3 adds {2, UpgradeV2ToV3} here.
const std::array<UpgradeStep, 1> kUpgradeSteps = {{{1, &UpgradeV1ToV2}}};

// Number of enumerators of each enum of program.h, for range checks.
constexpr uint8_t kRefKindCount = 4;
constexpr uint8_t kMergeRuleCount = 4;
constexpr uint8_t kSourceKindCount = 5;
constexpr uint8_t kArbitrationCount = 3;
constexpr uint8_t kChannelDirectionCount = 2;
constexpr uint8_t kChannelSemanticCount = 4;
constexpr uint8_t kBlendCurveCount = 4;
constexpr uint8_t kBlendModeCount = 2;
constexpr uint8_t kOutputKindCount = 4;
constexpr uint8_t kTargetKindCount = 4;
constexpr uint8_t kSpaceCount = 3;
constexpr uint8_t kEventEdgeCount = 3;
constexpr uint8_t kLocomotionModeCount = 4;
constexpr uint8_t kTapReduceCount = 5;
constexpr uint8_t kSensorKindCount = 5;
constexpr uint8_t kLoopModeCount = 3;
constexpr uint8_t kSyncRoleCount = 3;
constexpr uint8_t kManipCommitCount = 4;
constexpr uint8_t kOnTripCount = 3;
constexpr uint8_t kBridgeKindCount = 2;
constexpr uint8_t kJointSourceCount = 3;
constexpr uint8_t kUpAxisCount = 2;

// Fewest bytes one element of each kind encodes to (strings and nested
// vectors empty). A count is refused unless count * this fits in the
// bytes that remain.
constexpr size_t kStringMin = 4;
constexpr size_t kVectorMin = 4;
constexpr size_t kValueBytes = 1 + 4 + 4 * 4;
constexpr size_t kRefBytes = 1 + 4 + kValueBytes;
constexpr size_t kSlotMin = 1 + kValueBytes + 1 + kStringMin;
constexpr size_t kSourceMin = 1 + 4 + 1 + 1 + 1 + kStringMin;
constexpr size_t kChannelMin = 1 + 1 + 1 + 4 + kValueBytes + 1 + 4 + 4 + kStringMin;
constexpr size_t kOpMin = 4 + 2 + kVectorMin + 4 + 4 + kStringMin;
constexpr size_t kSlotWriteMin = kRefBytes + 4;
constexpr size_t kMachineMin = 4 + 4 + 4 + kVectorMin + kStringMin;
constexpr size_t kStateMin = 4 + 4 + 4 + 1 + 4 * kVectorMin + kStringMin;
constexpr size_t kTransitionMin = 4 + kRefBytes + 4 + 4 + 1 + 1 + 1 + kStringMin;
constexpr size_t kOutputMin =
    1 + 1 + kStringMin +                        // kind, always, label
    kRefBytes + 4 + 1 +                         // source, rigInput, hostKind
    1 + 1 + kRefBytes + 4 + 1 +                 // RigBinding
    4 + 4 + 4 + 4 +                             // LayerDrive
    kRefBytes + 1 + 4 + kVectorMin +            // Event
    1 + kRefBytes + 4 + 1 + 4 + 4 + 4 + 1;      // Locomotion
constexpr size_t kTapMin = 4 + 4 + 1 + 4 + kStringMin;
constexpr size_t kSensorMin = 1 + 4 + 4 + 4 + 4 + kVectorMin + 4 + kStringMin;
constexpr size_t kGoalMin = kRefBytes + 4 + 4 + 4 + kStringMin;
constexpr size_t kInertializeMin = 4 + 1 + 4 + 1 + kStringMin;
constexpr size_t kSafetyMin =
    kVectorMin + 8 + 8 + 2 * kVectorMin + 8 + 1 + 1 + kStringMin;
constexpr size_t kBridgeJointMin = 1 + 4 + 4 + 3 * 4 + 2 * kStringMin;
constexpr size_t kBridgeMin = 1 + 4 + kVectorMin + 8 + kStringMin;

uint32_t
LoadU32(const uint8_t *p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 |
           uint32_t(p[3]) << 24;
}

uint64_t
LoadU64(const uint8_t *p)
{
    return uint64_t(LoadU32(p)) | uint64_t(LoadU32(p + 4)) << 32;
}

void
StoreU32(uint8_t *p, uint32_t v)
{
    for (int k = 0; k < 4; ++k)
        p[k] = uint8_t(v >> (8 * k));
}

void
StoreU64(uint8_t *p, uint64_t v)
{
    for (int k = 0; k < 8; ++k)
        p[k] = uint8_t(v >> (8 * k));
}

bool
Refuse(std::string *error, const std::string &what)
{
    if (error)
        *error = what;
    return false;
}

/// Appends fields to a byte vector. The first failure is kept in `error`
/// and later calls still append, so callers check `ok` once at the end.
class Writer {
public:
    template <class T> using Arg = const T;

    /// The payload layout written: always kBrainFormatVersion outside
    /// the upgrader.
    uint32_t version = kBrainFormatVersion;
    std::vector<uint8_t> out;
    std::string error;
    bool ok = true;

    void Fail(const std::string &what)
    {
        if (ok)
            error = what;
        ok = false;
    }
    void U8(uint8_t v) { out.push_back(v); }
    void U16(uint16_t v)
    {
        out.push_back(uint8_t(v));
        out.push_back(uint8_t(v >> 8));
    }
    void U32(uint32_t v)
    {
        for (int k = 0; k < 4; ++k)
            out.push_back(uint8_t(v >> (8 * k)));
    }
    void U64(uint64_t v)
    {
        for (int k = 0; k < 8; ++k)
            out.push_back(uint8_t(v >> (8 * k)));
    }
    void I32(int32_t v) { U32(uint32_t(v)); }
    void F32(float v)
    {
        uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        U32(bits);
    }
    void F64(double v)
    {
        uint64_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        U64(bits);
    }
    void Bool(bool v, const char *) { U8(v ? 1 : 0); }
    template <class E> void Enum(E v, uint8_t count, const char *what)
    {
        if (uint8_t(v) >= count)
            Fail(std::string(what) + " " + std::to_string(unsigned(uint8_t(v))) +
                 " is out of range (it has " + std::to_string(unsigned(count)) +
                 " values)");
        U8(uint8_t(v));
    }
    void Str(const std::string &s, const char *what)
    {
        if (!Count(s.size(), what))
            return;
        out.insert(out.end(), s.begin(), s.end());
    }
    template <class T, class F>
    void Vec(const std::vector<T> &v, size_t, const char *what, F each)
    {
        if (!Count(v.size(), what))
            return;
        for (const T &e : v)
            each(*this, e);
    }

private:
    bool Count(size_t n, const char *what)
    {
        if (n > 0xffffffffu) {
            Fail(std::string(what) + " has " + std::to_string(n) +
                 " elements, more than a .brainexec count can hold");
            U32(0);
            return false;
        }
        U32(uint32_t(n));
        return true;
    }
};

/// Reads fields from [bytes, bytes + size). Every read is bounds-checked;
/// after the first failure every read yields zero and consumes nothing.
class Reader {
public:
    template <class T> using Arg = T;

    Reader(const uint8_t *bytes, size_t size, uint32_t payloadVersion)
        : version(payloadVersion), _p(bytes), _size(size)
    {
    }

    /// The payload layout read. Fields a later version added keep their
    /// defaults when an older payload is read.
    uint32_t version;
    std::string error;
    bool ok = true;

    size_t Remaining() const { return _size - _pos; }

    void Fail(const std::string &what)
    {
        if (ok)
            error = what;
        ok = false;
    }
    void U8(uint8_t &v) { v = Need(1) ? _p[_pos++] : uint8_t(0); }
    void U16(uint16_t &v)
    {
        v = 0;
        if (!Need(2))
            return;
        v = uint16_t(_p[_pos] | _p[_pos + 1] << 8);
        _pos += 2;
    }
    void U32(uint32_t &v)
    {
        v = 0;
        if (!Need(4))
            return;
        v = LoadU32(_p + _pos);
        _pos += 4;
    }
    void U64(uint64_t &v)
    {
        v = 0;
        if (!Need(8))
            return;
        v = LoadU64(_p + _pos);
        _pos += 8;
    }
    void I32(int32_t &v)
    {
        uint32_t bits;
        U32(bits);
        std::memcpy(&v, &bits, sizeof(v));
    }
    void F32(float &v)
    {
        uint32_t bits;
        U32(bits);
        std::memcpy(&v, &bits, sizeof(v));
    }
    void F64(double &v)
    {
        uint64_t bits;
        U64(bits);
        std::memcpy(&v, &bits, sizeof(v));
    }
    void Bool(bool &v, const char *what)
    {
        const size_t at = _pos;
        uint8_t b;
        U8(b);
        if (ok && b > 1)
            Fail(std::string(what) + " at payload byte " + std::to_string(at) +
                 " is " + std::to_string(unsigned(b)) + ", not 0 or 1");
        v = b == 1;
    }
    template <class E> void Enum(E &v, uint8_t count, const char *what)
    {
        const size_t at = _pos;
        uint8_t b;
        U8(b);
        if (ok && b >= count) {
            Fail(std::string(what) + " at payload byte " + std::to_string(at) +
                 " is " + std::to_string(unsigned(b)) +
                 ", out of range (it has " + std::to_string(unsigned(count)) +
                 " values)");
            b = 0;
        }
        v = E(b);
    }
    void Str(std::string &s, const char *what)
    {
        s.clear();
        uint32_t n;
        if (!Count(n, 1, what))
            return;
        s.assign(reinterpret_cast<const char *>(_p + _pos), n);
        _pos += n;
    }
    template <class T, class F>
    void Vec(std::vector<T> &v, size_t minBytes, const char *what, F each)
    {
        v.clear();
        uint32_t n;
        if (!Count(n, minBytes, what))
            return;
        const char *outer = _section;
        _section = what;
        v.resize(n);
        for (T &e : v) {
            each(*this, e);
            if (!ok)
                break;
        }
        _section = outer;
    }

private:
    bool Need(size_t n)
    {
        if (!ok)
            return false;
        if (Remaining() < n) {
            Fail("the file is truncated: " + std::string(_section) + " needs " +
                 std::to_string(n) + " bytes at payload byte " +
                 std::to_string(_pos) + " but " + std::to_string(Remaining()) +
                 " remain");
            return false;
        }
        return true;
    }
    // Reads a count and refuses one whose elements, at minBytes each,
    // cannot fit in what remains. Nothing is allocated before this passes.
    bool Count(uint32_t &n, size_t minBytes, const char *what)
    {
        const size_t at = _pos;
        U32(n);
        if (!ok) {
            n = 0;
            return false;
        }
        if (n > Remaining() / minBytes) {
            Fail(std::string(what) + " count " + std::to_string(n) +
                 " at payload byte " + std::to_string(at) +
                 " cannot fit in the " + std::to_string(Remaining()) +
                 " bytes that remain");
            n = 0;
            return false;
        }
        return true;
    }

    const uint8_t *_p;
    size_t _size;
    size_t _pos = 0;
    const char *_section = "the program header";
};

// The payload. Each Io lists the fields of one struct in file order;
// Writer and Reader share it, so the two cannot drift apart. A field a
// later format version added is guarded by the archive's version, so the
// same functions read and write every version the upgrader knows:
// version 2 appended fields to TransitionDef and OutputDef and a tail to
// the payload, and left everything version 1 has where it was.

template <class A>
void
Io(A &a, typename A::template Arg<Value> &v)
{
    a.Enum(v.type, kValueTypeCount, "a value type");
    a.I32(v.i);
    for (int k = 0; k < 4; ++k)
        a.F32(v.f[k]);
}

template <class A>
void
Io(A &a, typename A::template Arg<Ref> &r)
{
    a.Enum(r.kind, kRefKindCount, "a ref kind");
    a.U32(r.index);
    Io(a, r.constant);
}

template <class A, class V>
void
IoIndices(A &a, V &v, const char *what)
{
    a.Vec(v, 4, what, [](A &x, auto &e) { x.U32(e); });
}

template <class A>
void
Io(A &a, typename A::template Arg<SlotDef> &s)
{
    a.Enum(s.type, kValueTypeCount, "a slot type");
    Io(a, s.initial);
    a.Enum(s.merge, kMergeRuleCount, "a slot merge rule");
    a.Str(s.label, "a slot label");
}

template <class A>
void
Io(A &a, typename A::template Arg<SourceDef> &s)
{
    a.Enum(s.kind, kSourceKindCount, "a source kind");
    a.I32(s.priority);
    a.Enum(s.arbitration, kArbitrationCount, "a source arbitration");
    a.Bool(s.enabled, "a source enabled flag");
    a.Bool(s.upstream, "a source upstream flag");
    a.Str(s.label, "a source label");
}

template <class A>
void
Io(A &a, typename A::template Arg<ChannelDef> &c)
{
    a.Enum(c.type, kValueTypeCount, "a channel type");
    a.Enum(c.direction, kChannelDirectionCount, "a channel direction");
    a.Enum(c.semantic, kChannelSemanticCount, "a channel semantic");
    a.U32(c.slot);
    Io(a, c.defaultValue);
    a.Bool(c.hasRange, "a channel hasRange flag");
    a.F32(c.rangeMin);
    a.F32(c.rangeMax);
    a.Str(c.label, "a channel label");
}

template <class A>
void
Io(A &a, typename A::template Arg<OpDef> &o)
{
    a.U32(o.opName);
    a.U16(o.opVersion);
    a.Vec(o.inputs, kRefBytes, "an op's inputs", [](A &x, auto &e) { Io(x, e); });
    a.U32(o.firstWire);
    a.U32(o.firstState);
    a.Str(o.label, "an op label");
}

template <class A>
void
Io(A &a, typename A::template Arg<SlotWriteDef> &w)
{
    Io(a, w.source);
    a.U32(w.slot);
}

template <class A>
void
Io(A &a, typename A::template Arg<MachineDef> &m)
{
    a.U32(m.initialState);
    a.U32(m.parentState);
    a.U32(m.maxTransitionsPerTick);
    IoIndices(a, m.states, "a machine's states");
    a.Str(m.label, "a machine label");
}

template <class A>
void
Io(A &a, typename A::template Arg<StateDef> &s)
{
    a.U32(s.machine);
    a.U32(s.childMachine);
    a.U32(s.minTicks);
    a.Bool(s.resetOnEnter, "a state resetOnEnter flag");
    IoIndices(a, s.onEnter, "a state's onEnter outputs");
    IoIndices(a, s.onUpdate, "a state's onUpdate outputs");
    IoIndices(a, s.onExit, "a state's onExit outputs");
    IoIndices(a, s.transitions, "a state's transitions");
    a.Str(s.label, "a state label");
}

template <class A>
void
Io(A &a, typename A::template Arg<TransitionDef> &t)
{
    a.U32(t.to);
    Io(a, t.guard);
    a.I32(t.priority);
    a.U32(t.blendTicks);
    a.Enum(t.curve, kBlendCurveCount, "a transition blend curve");
    a.Enum(t.mode, kBlendModeCount, "a transition blend mode");
    a.Bool(t.interruptible, "a transition interruptible flag");
    a.Str(t.label, "a transition label");
    if (a.version >= 2)
        IoIndices(a, t.inertializers, "a transition's inertializers");
}

template <class A>
void
Io(A &a, typename A::template Arg<OutputDef> &o)
{
    a.Enum(o.kind, kOutputKindCount, "an output kind");
    a.Bool(o.always, "an output always flag");
    a.Str(o.label, "an output label");
    Io(a, o.source);
    a.U32(o.rigInput);
    a.U8(o.hostKind);
    a.Enum(o.targetKind, kTargetKindCount, "an output target kind");
    a.Enum(o.space, kSpaceCount, "an output space");
    Io(a, o.weight);
    a.F32(o.smoothing);
    a.Bool(o.holdOnExit, "an output holdOnExit flag");
    a.F32(o.value);
    a.U32(o.fadeTicks);
    a.F32(o.rangeMin);
    a.F32(o.rangeMax);
    Io(a, o.trigger);
    a.Enum(o.edge, kEventEdgeCount, "an output event edge");
    a.U32(o.windowTicks);
    IoIndices(a, o.payloadSlots, "an output's payload slots");
    a.Enum(o.mode, kLocomotionModeCount, "an output locomotion mode");
    Io(a, o.move);
    a.U32(o.rootInput);
    a.U8(o.rootHostKind);
    a.F32(o.maxSpeed);
    a.F32(o.maxAccel);
    a.F32(o.turnRate);
    a.Bool(o.deterministic, "an output deterministic flag");
    if (a.version >= 2) {
        a.U32(o.clipTimeInput);
        a.U8(o.clipTimeHostKind);
        a.U32(o.clipWeightInput);
        a.U8(o.clipWeightHostKind);
        a.U32(o.clipParamInput);
        a.U8(o.clipParamHostKind);
        a.U32(o.clipParamInputY);
        a.U8(o.clipParamYHostKind);
        a.F64(o.clipLength);
        Io(a, o.rate);
        a.F32(o.rateValue);
        Io(a, o.param);
        a.Enum(o.loop, kLoopModeCount, "an output loop mode");
        a.U32(o.syncGroup);
        a.Enum(o.syncRole, kSyncRoleCount, "an output sync role");
    }
}

template <class A>
void
Io(A &a, typename A::template Arg<TapDef> &t)
{
    a.U32(t.rigOpOutput);
    a.U32(t.slot);
    a.Enum(t.reduce, kTapReduceCount, "a tap reduce");
    a.F32(t.confidence);
    a.Str(t.label, "a tap label");
}

template <class A>
void
Io(A &a, typename A::template Arg<SensorDef> &s)
{
    a.Enum(s.kind, kSensorKindCount, "a sensor kind");
    a.F32(s.range);
    a.F32(s.fov);
    a.U32(s.periodTicks);
    a.U32(s.originInput);
    a.Vec(s.filterTags, kStringMin, "a sensor's filter tags",
          [](A &x, auto &e) { x.Str(e, "a sensor filter tag"); });
    a.U32(s.resultSlot);
    a.Str(s.label, "a sensor label");
}

template <class A>
void
Io(A &a, typename A::template Arg<GoalDef> &g)
{
    Io(a, g.score);
    a.F32(g.weight);
    a.U32(g.commitTicks);
    a.U32(g.enterState);
    a.Str(g.label, "a goal label");
}

template <class A>
void
Io(A &a, typename A::template Arg<InertializeDef> &i)
{
    a.U32(i.triggerInput);
    a.U8(i.triggerHostKind);
    a.U32(i.durationInput);
    a.U8(i.durationHostKind);
    a.Str(i.label, "an inertializer label");
}

template <class A, class V>
void
IoDoubles(A &a, V &v, const char *what)
{
    a.Vec(v, 8, what, [](A &x, auto &e) { x.F64(e); });
}

template <class A>
void
Io(A &a, typename A::template Arg<SafetyDef> &s)
{
    IoIndices(a, s.guards, "a safety's guards");
    a.F64(s.maxVelocity);
    a.F64(s.maxTorque);
    IoDoubles(a, s.lowerLimits, "a safety's lower limits");
    IoDoubles(a, s.upperLimits, "a safety's upper limits");
    a.F64(s.watchdog);
    a.Bool(s.estop, "a safety estop flag");
    a.Enum(s.onTrip, kOnTripCount, "a safety onTrip");
    a.Str(s.label, "a safety label");
}

template <class A>
void
Io(A &a, typename A::template Arg<BridgeJointDef> &j)
{
    a.Enum(j.source, kJointSourceCount, "a bridge joint source");
    a.U32(j.index);
    a.U32(j.parent);
    for (int k = 0; k < 3; ++k)
        a.F32(j.axis[k]);
    a.Str(j.rigJoint, "a bridge joint's rig joint");
    a.Str(j.hardwareJoint, "a bridge joint's hardware joint");
}

template <class A>
void
Io(A &a, typename A::template Arg<HardwareBridgeDef> &b)
{
    a.Enum(b.kind, kBridgeKindCount, "a bridge kind");
    a.U32(b.safety);
    a.Vec(b.joints, kBridgeJointMin, "a bridge's joints",
          [](A &x, auto &e) { Io(x, e); });
    a.F64(b.rate);
    a.Str(b.label, "a bridge label");
}

template <class A, class V>
void
IoTable(A &a, V &v, size_t minBytes, const char *what)
{
    a.Vec(v, minBytes, what, [](A &x, auto &e) { Io(x, e); });
}

/// Everything of a Program except formatVersion, which the header holds.
template <class A>
void
IoPayload(A &a, typename A::template Arg<Program> &p)
{
    a.F64(p.tickRate);
    a.U64(p.seed);
    a.U32(p.rig.rigexecFormatVersion);
    a.U32(p.rig.registryAbiVersion);
    a.U64(p.rig.tableHash);
    a.U32(p.entryMachine);
    a.U32(p.manipReleaseBlendTicks);
    a.U32(p.manipHeldSlot);
    a.U32(p.opStateWords);
    IoTable(a, p.slots, kSlotMin, "the slot table");
    IoTable(a, p.sources, kSourceMin, "the source table");
    IoTable(a, p.channels, kChannelMin, "the channel table");
    a.Vec(p.opNames, kStringMin, "the op name table",
          [](A &x, auto &e) { x.Str(e, "an op name"); });
    IoTable(a, p.ops, kOpMin, "the op table");
    a.Vec(p.wires, 1, "the wire table",
          [](A &x, auto &e) { x.Enum(e, kValueTypeCount, "a wire type"); });
    IoTable(a, p.slotWrites, kSlotWriteMin, "the slot write table");
    IoTable(a, p.machines, kMachineMin, "the machine table");
    IoTable(a, p.states, kStateMin, "the state table");
    IoTable(a, p.transitions, kTransitionMin, "the transition table");
    IoTable(a, p.outputs, kOutputMin, "the output table");
    IoTable(a, p.taps, kTapMin, "the tap table");
    IoTable(a, p.sensors, kSensorMin, "the sensor table");
    IoTable(a, p.goals, kGoalMin, "the goal table");
    if (a.version >= 2) {
        a.Enum(p.manipCommit, kManipCommitCount, "the manip commit");
        a.U32(p.manipLayerInput);
        a.Bool(p.manipPauseWhileHeld, "the manip pauseWhileHeld flag");
        a.F64(p.innerRate);
        a.Enum(p.upAxis, kUpAxisCount, "the up axis");
        a.F64(p.metersPerUnit);
        IoTable(a, p.inertializers, kInertializeMin, "the inertializer table");
        IoTable(a, p.safeties, kSafetyMin, "the safety table");
        IoTable(a, p.bridges, kBridgeMin, "the bridge table");
    }
}

/// Format 1 to 2: decodes the version 1 payload, in which none of the
/// fields version 2 added exist, and encodes the same program as version
/// 2 with those fields at their defaults (no clip on any layer drive, no
/// inertializers, manip commit none, inner rate 0, USD's fallback stage
/// conventions (up axis Y, 0.01 metres per unit), no safeties, no
/// bridges). The program is not validated here: ReadProgram validates the
/// result as it does any file.
bool
UpgradeV1ToV2(const std::vector<uint8_t> &payload,
              std::vector<uint8_t> *upgraded, std::string *error)
{
    Program program;
    Reader reader(payload.data(), payload.size(), 1);
    IoPayload(reader, program);
    if (reader.ok && reader.Remaining() != 0)
        reader.Fail(std::to_string(reader.Remaining()) +
                    " unexpected bytes follow the program");
    if (!reader.ok)
        return Refuse(error, reader.error);
    Writer writer;
    writer.version = 2;
    IoPayload(writer, program);
    if (!writer.ok)
        return Refuse(error, writer.error);
    *upgraded = std::move(writer.out);
    return true;
}

} // namespace

namespace internal {

uint64_t
Fnv1a64(const uint8_t *bytes, size_t size)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t k = 0; k < size; ++k)
        h = (h ^ bytes[k]) * 0x100000001b3ull;
    return h;
}

bool
SealImage(std::vector<uint8_t> *image)
{
    if (!image || image->size() < kMinImageSize || image->size() > 0xffffffffu)
        return false;
    StoreU32(image->data() + kSizeOffset, uint32_t(image->size()));
    const size_t body = image->size() - kChecksumSize;
    StoreU64(image->data() + body, Fnv1a64(image->data(), body));
    return true;
}

bool
WrapPayload(uint32_t version, const std::vector<uint8_t> &payload,
            std::vector<uint8_t> *image, std::string *error)
{
    if (!image)
        return Refuse(error, "no image vector was given to write into");
    if (payload.size() > 0xffffffffu - kMinImageSize)
        return Refuse(error, "the program is " + std::to_string(payload.size()) +
                             " bytes, more than a .brainexec file can hold (4 GiB)");
    std::vector<uint8_t> out;
    out.reserve(payload.size() + kMinImageSize);
    out.insert(out.end(), kMagic, kMagic + kMagicSize);
    out.resize(kHeaderSize);
    StoreU32(out.data() + kVersionOffset, version);
    out.insert(out.end(), payload.begin(), payload.end());
    out.resize(out.size() + kChecksumSize);
    SealImage(&out);
    *image = std::move(out);
    return true;
}

bool
UpgradePayload(uint32_t fromVersion, uint32_t toVersion,
               const UpgradeStep *steps, size_t stepCount,
               std::vector<uint8_t> *payload, std::string *error)
{
    if (!payload)
        return Refuse(error, "no payload was given to upgrade");
    if (fromVersion > toVersion)
        return Refuse(error, "cannot upgrade format version " +
                             std::to_string(fromVersion) + " down to version " +
                             std::to_string(toVersion));
    for (uint32_t v = fromVersion; v < toVersion; ++v) {
        const UpgradeStep *step = nullptr;
        for (size_t k = 0; k < stepCount && !step; ++k)
            if (steps[k].fromVersion == v && steps[k].upgrade)
                step = &steps[k];
        if (!step)
            return Refuse(error, "there is no upgrader from format version " +
                                 std::to_string(v) + " (the file is version " +
                                 std::to_string(fromVersion) + ", this usdBrain reads version " +
                                 std::to_string(toVersion) +
                                 "); recompile the brain from its source");
        std::vector<uint8_t> upgraded;
        std::string why;
        if (!step->upgrade(*payload, &upgraded, &why))
            return Refuse(error, "upgrading the file from format version " +
                                 std::to_string(v) + " to " + std::to_string(v + 1) +
                                 " failed: " + (why.empty() ? "no reason given" : why));
        *payload = std::move(upgraded);
    }
    return true;
}

bool
ReadProgramWithUpgraders(const uint8_t *bytes, size_t size,
                         const UpgradeStep *steps, size_t stepCount,
                         Program *program, std::string *error)
{
    if (!program)
        return Refuse(error, "no program was given to read into");
    if (!bytes)
        return Refuse(error, "no bytes were given to read");
    if (size >= kMagicSize && std::memcmp(bytes, kMagic, kMagicSize) != 0)
        return Refuse(error, "not a .brainexec file: the magic is not \"BRAINEXE\"");
    if (size < kMinImageSize)
        return Refuse(error, "the file is truncated: it has " + std::to_string(size) +
                             " bytes and the smallest .brainexec has " +
                             std::to_string(kMinImageSize));
    const uint32_t version = LoadU32(bytes + kVersionOffset);
    if (version > kBrainFormatVersion)
        return Refuse(error, "the file is .brainexec format version " +
                             std::to_string(version) +
                             " but this usdBrain reads up to version " +
                             std::to_string(kBrainFormatVersion) +
                             "; recompile with a newer usdBrain to read it");
    const uint32_t stampedSize = LoadU32(bytes + kSizeOffset);
    if (stampedSize != size)
        return Refuse(error, "the file's size field says " + std::to_string(stampedSize) +
                             " bytes but " + std::to_string(size) +
                             " were given (truncated or padded file)");
    const size_t body = size - kChecksumSize;
    const uint64_t stamped = LoadU64(bytes + body);
    if (stamped != Fnv1a64(bytes, body))
        return Refuse(error, "the file's checksum does not match its contents "
                             "(corrupted file)");

    const uint8_t *payload = bytes + kHeaderSize;
    size_t payloadSize = body - kHeaderSize;
    std::vector<uint8_t> upgraded;
    if (version < kBrainFormatVersion) {
        upgraded.assign(payload, payload + payloadSize);
        if (!UpgradePayload(version, kBrainFormatVersion, steps, stepCount,
                            &upgraded, error))
            return false;
        // An empty vector may have a null data(); the reader never
        // dereferences a zero-sized range.
        payload = upgraded.data();
        payloadSize = upgraded.size();
    }

    Program decoded;
    Reader reader(payload, payloadSize, kBrainFormatVersion);
    IoPayload(reader, decoded);
    if (reader.ok && reader.Remaining() != 0)
        reader.Fail(std::to_string(reader.Remaining()) +
                    " unexpected bytes follow the program");
    if (!reader.ok)
        return Refuse(error, reader.error);
    decoded.formatVersion = kBrainFormatVersion;
    std::string why;
    if (!ValidateProgram(decoded, &why))
        return Refuse(error, "the file holds an invalid program: " + why);
    *program = std::move(decoded);
    return true;
}

} // namespace internal

bool
WriteProgram(const Program &program, std::vector<uint8_t> *bytes,
             std::string *error)
{
    if (!bytes)
        return Refuse(error, "no byte vector was given to write into");
    bytes->clear();
    std::string why;
    if (!ValidateProgram(program, &why))
        return Refuse(error, "cannot write an invalid program: " + why);
    Writer writer;
    IoPayload(writer, program);
    if (!writer.ok)
        return Refuse(error, "cannot write the program: " + writer.error);
    return internal::WrapPayload(kBrainFormatVersion, writer.out, bytes, error);
}

bool
ReadProgram(const uint8_t *bytes, size_t size, Program *program,
            std::string *error)
{
    return internal::ReadProgramWithUpgraders(
        bytes, size, kUpgradeSteps.data(), kUpgradeSteps.size(), program, error);
}

bool
PeekFormatVersion(const uint8_t *bytes, size_t size, uint32_t *version)
{
    if (!bytes || !version || size < kVersionOffset + 4)
        return false;
    if (std::memcmp(bytes, kMagic, kMagicSize) != 0)
        return false;
    *version = LoadU32(bytes + kVersionOffset);
    return true;
}

} // namespace brain
