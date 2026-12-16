#ifndef BRAIN_RUNTIME_IMPL_H
#define BRAIN_RUNTIME_IMPL_H

/// Private to brainRuntime: the instance behind Brain. Everything a tick
/// changes lives in detail::State, so Snapshot and Restore have one place
/// to walk; everything else here is derived from the Program in Create or
/// is per-tick scratch that the next tick rebuilds.

#include "brainBinary/hostKinds.h"
#include "brainOps/ops.h"
#include "brainRuntime/runtime.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace brain {
namespace detail {

/// No host kind: a value type no rig input can take.
inline constexpr uint8_t kHostKindNone = 0xff;

inline bool
ValidType(ValueType t)
{
    return uint8_t(t) < kValueTypeCount;
}

/// \p v with unused components zeroed and bools as 0 or 1, so values that
/// came from outside keep Value's bitwise-equality invariant.
inline Value
Canon(const Value &v)
{
    Value x;
    x.type = v.type;
    const int n = ValueTypeFloatCount(v.type);
    if (n) {
        for (int k = 0; k < n; ++k)
            x.f[k] = v.f[k];
    } else if (v.type == ValueType::Int) {
        x.i = v.i;
    } else {
        x.i = v.i != 0;
    }
    return x;
}

/// A value of \p t that reads as \p b through AsBool.
inline Value
BoolLike(ValueType t, bool b)
{
    Value x;
    x.type = t;
    if (ValueTypeFloatCount(t))
        x.f[0] = b ? 1.0f : 0.0f;
    else
        x.i = b;
    return x;
}

/// True when every float component \p v's type uses is finite.
inline bool
IsFinite(const Value &v)
{
    const int n = ValueTypeFloatCount(v.type);
    for (int k = 0; k < n; ++k)
        if (!std::isfinite(v.f[k]))
            return false;
    return true;
}

/// The one NaN the brain stores and sends. A NaN made by arithmetic has
/// the CPU's default pattern (0xffc00000 on x86, 0x7fc00000 on ARM, RISC-V
/// and wasm), so every float is passed through CanonNaN where it enters
/// instance state or leaves for the host.
inline constexpr uint32_t kCanonNaNBits = 0x7fc00000u;

/// \p v, or the canonical quiet NaN when \p v is any NaN. Infinities and
/// every other value pass through bit for bit.
inline float
CanonNaN(float v)
{
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof(bits));
    if ((bits & 0x7fffffffu) > 0x7f800000u) {
        bits = kCanonNaNBits;
        std::memcpy(&v, &bits, sizeof(v));
    }
    return v;
}

/// CanonNaN over the float components \p v's type uses; the others are
/// zero by Value's invariant.
inline void
CanonNaNs(Value &v)
{
    const int n = ValueTypeFloatCount(v.type);
    for (int k = 0; k < n; ++k)
        v.f[k] = CanonNaN(v.f[k]);
}

/// The host kind a dragged value takes when no output targets its input.
inline uint8_t
InferHostKind(ValueType t)
{
    switch (t) {
    case ValueType::Float: return kHostKindDouble;
    case ValueType::Bool: return kHostKindBool;
    case ValueType::Int: return kHostKindInt;
    case ValueType::Float3: return kHostKindVec3d;
    case ValueType::Quatf: return kHostKindMatrix4d;
    default: return kHostKindNone;
    }
}

struct BlendState {
    bool active = false;
    uint32_t from = kNone;  // the state fading out
    uint32_t elapsed = 0;   // ticks since the transition's tick
    uint32_t ticks = 0;     // blendTicks of the transition
    uint8_t curve = 0;
    bool interruptible = true;
};

struct MachineState {
    uint32_t active = kNone; // kNone while the parent state is not active
    uint32_t last = kNone;   // the state to resume; kNone if never active
    uint32_t ticksInState = 0;
    BlendState blend;
};

/// Per output, the fields of every kind; a kind leaves the others zero.
struct OutputState {
    // RigBinding
    bool smoothOn = false;
    float smoothValue[4] = {0, 0, 0, 0};
    float smoothVel[4] = {0, 0, 0, 0};
    bool held = false;    // inactive, contributing lastValue (holdOnExit)
    bool hasLast = false; // lastValue is what it last contributed
    Value lastValue;
    // LayerDrive
    float influence = 0;   // what it contributes while writing
    bool writing = false;
    uint32_t fadeStep = 0; // 0 .. fadeTicks; the fade weight's numerator
    float level = 0;       // clamped value * activation, last active tick
    // LayerDrive with a clip. clipPos is the clip's position in clip
    // units (1 / kClipUnitsPerTick ticks): in [0, L) for Loop, [0, L] for
    // Once and [0, 2L) for PingPong, whose second half plays backwards.
    bool clipPlaying = false;
    uint64_t clipPos = 0;
    // Locomotion
    float velocity[3] = {0, 0, 0};
    // Event
    bool prevTrigger = false;
    uint64_t lastFire = 0; // tick it last fired or opened; 0 if never
    bool open = false;     // its window is open (windowTicks > 0)
};

inline constexpr uint8_t kDragNone = 0;
inline constexpr uint8_t kDragHeld = 1;
inline constexpr uint8_t kDragReleasing = 2;

/// One rig host input the brain writes or a drag overrides.
struct TargetState {
    uint32_t rigInput = kNone;
    uint8_t hostKind = kHostKindNone;
    bool hasLast = false; // the last action on the input was a Set
    Value last;
    uint8_t dragMode = kDragNone;
    Value dragValue;
    uint32_t releaseK = 0; // release blend ticks done
    bool pending = false;  // a PushDrag waits for the next tick
    bool pendingHeld = false;
    Value pendingValue;
    // Brain::SetHeld: held from outside, with no value of the brain's own
    // replaced; it counts toward the manip held flag and GetHeldRigInputs.
    bool hostHeld = false;
    bool hostHeldPending = false; // a SetHeld waits for the next tick
    bool hostHeldNext = false;
    // Scratch of one tick, never in a snapshot: step 1 saw the drag
    // released, and step 6 reports it.
    bool released = false;
    Value releasedValue;
};

/// One sync group: the normalised phase its clips share, as a fraction
/// of 2^64, and whether any member played on the last tick.
struct SyncState {
    uint64_t phase = 0;
    bool playing = false;
};

/// One inertializer: the pulse number last raised (0 before the first),
/// the ticks its inputs are still held for, and the blend ticks of the
/// transition that raised it.
struct InertState {
    uint32_t pulse = 0;
    uint32_t holdLeft = 0;
    uint32_t ticks = 0;
};

/// What a program target is written with.
inline constexpr uint8_t kRoleOutputs = 0;       // its outputs' value
inline constexpr uint8_t kRoleClipWeight = 1;    // a clip drive's influence
inline constexpr uint8_t kRoleClipTime = 2;      // a clip's time, seconds
inline constexpr uint8_t kRoleClipParamX = 3;    // param, first component
inline constexpr uint8_t kRoleClipParamY = 4;    // param, second component
inline constexpr uint8_t kRoleInertTrigger = 5;  // an inertializer's pulse
inline constexpr uint8_t kRoleInertDuration = 6; // its blend time, seconds

struct TapState {
    uint32_t fed = 0; // feeds since the last tick
    Value acc;        // their reduction
};

struct SensorState {
    bool hasAnswer = false; // lands in the result slot on the next tick
    Value answer;
    float confidence = 1;
    bool hasInjected = false; // a replayed answer for the next tick's query
    Value injected;
    float injectedConfidence = 1;
};

/// All mutable instance state. Snapshot writes exactly this.
struct State {
    uint64_t tick = 0;
    std::vector<Value> slots;
    std::vector<SlotMeta> meta;
    std::vector<uint32_t> opState;
    uint32_t currentGoal = kNone;
    uint32_t ticksSinceSwitch = 0;
    std::vector<MachineState> machines;
    std::vector<uint32_t> fired;
    std::vector<OutputState> outputs;
    std::vector<TargetState> targets;      // program targets, by rigInput
    std::vector<TargetState> extraTargets; // drag- or hold-only targets, by rigInput
    std::vector<uint8_t> sourceEnabled;    // per source, 0 or 1
    std::vector<uint8_t> pushSet;          // [channel * sources + source]
    std::vector<Value> pushValue;
    std::vector<TapState> taps;
    std::vector<SensorState> sensors;
    std::vector<SyncState> sync;   // per sync group
    std::vector<InertState> inert; // per inertializer
};

struct UpstreamLink {
    const Brain *mind = nullptr;
    // (this brain's In channel, the mind's Out channel)
    std::vector<std::pair<uint32_t, uint32_t>> channels;
};

/// Weighted blend of same-typed values. One contributor passes through
/// bit for bit. Quatf is a normalised lerp, signs aligned to the first.
/// Bool and Int cannot blend: the heaviest contributor wins, ties lowest.
struct Blend {
    Value first;
    float sum[4] = {0, 0, 0, 0};
    float total = 0;
    float best = 0;
    uint32_t count = 0;

    void Add(const Value &v, float w);
    bool Result(Value *out) const;
};

} // namespace detail

struct Brain::Impl {
    std::shared_ptr<const Program> program;
    Host *host = nullptr;
    uint64_t seed = 0;
    float dt = 0;
    uint64_t programHash = 0; // FNV-1a 64 of the program's .brainexec bytes
    uint64_t shapeHash = 0;

    // Derived from the program in Create.
    std::vector<const OpInfo *> opInfos;
    std::vector<uint32_t> breakOps;     // ops with breaksCycle, in order
    std::vector<uint32_t> machineOrder; // reachable machines, parents first
    std::vector<uint8_t> machineReached; // per machine: it is in machineOrder
    size_t firedMax = 0; // most transitions one tick can take
    std::vector<std::vector<uint32_t>> stateHold; // onEnter + onUpdate, deduped
    std::vector<uint32_t> outputTarget;  // output -> index in state.targets
    std::vector<uint32_t> targetFirst;   // target -> first in targetOutputs
    std::vector<uint32_t> targetOutputs; // contributing outputs, ascending
    /// Per target: a kRole constant, and for the roles other than
    /// kRoleOutputs the one output or inertializer behind it.
    std::vector<uint8_t> targetRole;
    std::vector<uint32_t> targetOwner;
    /// Per output: its clip's length in clip units, 0 without a clip.
    std::vector<uint64_t> clipLength;
    /// Sync group -> its member outputs, ascending.
    std::vector<uint32_t> syncFirst;
    std::vector<uint32_t> syncMembers;
    double clipUnitsPerSecond = 0; // kClipUnitsPerTick * tickRate
    std::vector<detail::UpstreamLink> upstream; // per source

    // Scratch, rebuilt by every tick.
    std::vector<Value> wires;
    std::vector<Value> pendingWrites;
    std::vector<float> activation;
    std::vector<uint8_t> exitPulse;
    std::vector<uint32_t> mark;
    uint32_t stamp = 0;
    std::vector<Value> payload;
    bool rigTouched = false;

    detail::State state;

    /// Rig inputs the host still holds from ticks a Restore abandoned,
    /// ascending; the next tick resets them. Not instance state.
    std::vector<uint32_t> pendingResets;

    bool recording = false;
    std::vector<InputEvent> events;

    bool Build(std::string *error);
    void ResetState();
    uint64_t ComputeShapeHash() const;

    const Value &Resolve(const Ref &r) const;
    detail::TargetState *FindTarget(uint32_t rigInput);
    const detail::TargetState *FindTarget(uint32_t rigInput) const;

    // tick.cpp
    void Tick();
    void SampleInputs();
    void ReadTapsAndSensors();
    void RunOps();
    void StepGoals();
    void StepMachines();
    void CommitSlots();
    void WriteSlot(uint32_t slot, const Value &value, float confidence,
                   uint32_t source);
    void ExitState(uint32_t state);
    void Activate(uint32_t machine, uint32_t state, bool resumed);
    void TakeTransition(uint32_t machine, uint32_t transition);
    void ForceState(uint32_t state);

    // rig.cpp
    void WriteRig();
    void ComputeActivation();
    void AccumMachine(uint32_t machine, float scale);
    void AccumState(uint32_t state, float weight);
    void StepLocomotion();
    bool BrainValue(uint32_t target, Value *out, double *exact, bool *hasExact);
    void UpdateBinding(uint32_t output, detail::Blend *blend, bool *anyHeld);
    void StepLayerDrives();
    void UpdateLayerDrive(uint32_t output);
    void StepClips();
    int64_t ClipAdvance(uint32_t output) const;
    uint64_t ClipCycle(uint32_t output) const;
    uint64_t ClipTimeUnits(uint32_t output) const;
    void RaiseInertializers(const TransitionDef &transition);
    void ReportReleases();
    bool FinishTarget(detail::TargetState &target, const Value *brainValue,
                      const double *exact);
    void EmitEvent(uint32_t output, EventPhase phase);
    void FireEvents();
    void QuerySensors();

    // snapshot.cpp
    size_t Snapshot(uint8_t *out, size_t cap) const;
    size_t SnapshotMaxSize(size_t dragOnlyInputs) const;
    bool Restore(const uint8_t *in, size_t size);
};

} // namespace brain

#endif
