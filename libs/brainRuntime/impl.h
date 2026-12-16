#ifndef BRAIN_RUNTIME_IMPL_H
#define BRAIN_RUNTIME_IMPL_H

/// Private to brainRuntime: the instance behind Brain. Everything a tick
/// changes lives in detail::State, so Snapshot and Restore have one place
/// to walk; everything else here is derived from the Program in Create or
/// is per-tick scratch that the next tick rebuilds.

#include "brainOps/ops.h"
#include "brainRuntime/runtime.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace brain {
namespace detail {

// Host value kinds, numbered as rigExec::RigExecHostValueKind.
inline constexpr uint8_t kHostDouble = 0;
inline constexpr uint8_t kHostFloat = 1;
inline constexpr uint8_t kHostBool = 2;
inline constexpr uint8_t kHostInt = 3;
inline constexpr uint8_t kHostMatrix4d = 4;
inline constexpr uint8_t kHostVec3d = 6;
inline constexpr uint8_t kHostVec3f = 7;
inline constexpr uint8_t kHostNone = 0xff;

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

inline bool
Convertible(ValueType t, uint8_t hostKind)
{
    switch (t) {
    case ValueType::Float: return hostKind == kHostDouble || hostKind == kHostFloat;
    case ValueType::Bool: return hostKind == kHostBool;
    case ValueType::Int: return hostKind == kHostInt;
    case ValueType::Float3:
        return hostKind == kHostMatrix4d || hostKind == kHostVec3d ||
               hostKind == kHostVec3f;
    case ValueType::Quatf: return hostKind == kHostMatrix4d;
    default: return false;
    }
}

/// The host kind a dragged value takes when no output targets its input.
inline uint8_t
InferHostKind(ValueType t)
{
    switch (t) {
    case ValueType::Float: return kHostDouble;
    case ValueType::Bool: return kHostBool;
    case ValueType::Int: return kHostInt;
    case ValueType::Float3: return kHostVec3d;
    case ValueType::Quatf: return kHostMatrix4d;
    default: return kHostNone;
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
    float influence = 0;
    bool writing = false;
    // Locomotion
    float velocity[3] = {0, 0, 0};
    // Event
    bool prevTrigger = false;
    uint64_t lastFire = 0; // tick it last fired; 0 if never
};

inline constexpr uint8_t kDragNone = 0;
inline constexpr uint8_t kDragHeld = 1;
inline constexpr uint8_t kDragReleasing = 2;

/// One rig host input the brain writes or a drag overrides.
struct TargetState {
    uint32_t rigInput = kNone;
    uint8_t hostKind = kHostNone;
    bool hasLast = false; // the last action on the input was a Set
    Value last;
    uint8_t dragMode = kDragNone;
    Value dragValue;
    uint32_t releaseK = 0; // release blend ticks done
    bool pending = false;  // a PushDrag waits for the next tick
    bool pendingHeld = false;
    Value pendingValue;
};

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
    std::vector<TargetState> extraTargets; // drag-only targets, by rigInput
    std::vector<uint8_t> pushSet;          // [channel * sources + source]
    std::vector<Value> pushValue;
    std::vector<TapState> taps;
    std::vector<SensorState> sensors;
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
    uint64_t shapeHash = 0;

    // Derived from the program in Create.
    std::vector<const OpInfo *> opInfos;
    std::vector<uint32_t> breakOps;     // ops with breaksCycle, in order
    std::vector<uint32_t> machineOrder; // reachable machines, parents first
    std::vector<std::vector<uint32_t>> stateHold; // onEnter + onUpdate, deduped
    std::vector<uint32_t> outputTarget;  // output -> index in state.targets
    std::vector<uint32_t> targetFirst;   // target -> first in targetOutputs
    std::vector<uint32_t> targetOutputs; // contributing outputs, ascending
    std::vector<detail::UpstreamLink> upstream; // per source

    // Scratch, rebuilt by every tick.
    std::vector<Value> wires;
    std::vector<Value> pendingWrites;
    std::vector<uint8_t> slotWritten;
    std::vector<float> activation;
    std::vector<uint8_t> exitPulse;
    std::vector<uint32_t> mark;
    uint32_t stamp = 0;
    std::vector<Value> payload;
    bool rigTouched = false;

    detail::State state;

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
    void ExitState(uint32_t state);
    void Deactivate(uint32_t machine);
    void Activate(uint32_t machine, uint32_t state, bool resumed);
    void TakeTransition(uint32_t machine, uint32_t transition);
    void ForceState(uint32_t state);

    // rig.cpp
    void WriteRig();
    void ComputeActivation();
    void AccumMachine(uint32_t machine, float scale);
    void AccumState(uint32_t state, float weight);
    void StepLocomotion();
    bool BrainValue(uint32_t target, Value *out);
    void UpdateBinding(uint32_t output, detail::Blend *blend, bool *anyHeld);
    bool UpdateLayerDrive(uint32_t output, float *influence);
    void FinishTarget(detail::TargetState &target, const Value *brainValue);
    void FireEvents();
    void QuerySensors();

    // snapshot.cpp
    size_t Snapshot(uint8_t *out, size_t cap) const;
    bool Restore(const uint8_t *in, size_t size);
};

} // namespace brain

#endif
