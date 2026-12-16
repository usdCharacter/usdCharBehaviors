#ifndef BRAIN_RUNTIME_RUNTIME_H
#define BRAIN_RUNTIME_RUNTIME_H

/// The brain runtime: one Brain instance ticks one character's compiled
/// Program on a fixed step. USD-free, and free of rigExec too: the rig is
/// reached through Host, which adapters implement over
/// rigExec::RigExecHostInputs (brainRig) or over an engine's C callbacks
/// (brain_c).
///
/// Determinism contract: the same Program, seed, and per-tick history of
/// PushInput / PushDrag / FeedTap / sensor answers give bit-identical
/// slots, states, rig writes and events. No wall clock, no allocation
/// that depends on addresses, no unordered iteration. One Brain is used
/// from one thread at a time; separate Brains share nothing mutable.
///
/// One Tick (spec "Runtime and tick model"):
///  1. Sample inputs: for each In channel, arbitrate what sources pushed
///     since the last tick (and upstream brains' out channels) by source
///     priority and arbitration, clamp to the channel range, write the
///     channel slot. A channel nobody wrote takes its default. Event
///     channels are 1 for exactly the tick after a push.
///  2. Read taps: values fed since the last tick become tap slots, with
///     the tap's confidence; sensor answers from the last tick's queries
///     land in their result slots.
///  3. Run the op list in order. Ops read committed slot values (as of
///     after steps 1-2) and wires; SlotWrites go to a pending buffer.
///  4. Pick the winning Goal (if any), then step state machines, parents
///     before children: guards in list order, at most
///     maxTransitionsPerTick per machine; exit and enter outputs fire.
///  5. Commit pending slot writes (with merge rules), stamped with the
///     tick; set the manip held slot.
///  6. Write the rig: RigBindings, LayerDrives and Locomotion compute
///     their values (transition cross-fades, weights, smoothing, fades,
///     drag overrides and release blends) and go to Host::SetRigInput,
///     then one CommitRigInputs. Events fire. Sensor queries go out.
///     Out channels publish their slots.
/// The host then evaluates the rig and feeds taps for the next tick.

#include "brainBinary/program.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace brain {

/// Everything outside the brain. Calls arrive only inside Tick, on the
/// ticking thread. `hostKind` is numbered as rigExec::RigExecHostValueKind
/// and `data` points at one element of that kind (double, float, uint8_t
/// bool, int32_t, double[3], float[3], or double[16] row-major). The
/// brain ignores the bool the rig calls return: a refused write is the
/// host's to report (brainRig's RigHost counts them).
class Host {
public:
    virtual ~Host() = default;
    virtual bool SetRigInput(uint32_t input, uint8_t hostKind,
                             const void *data) = 0;
    /// The input goes back to what the rig holds without a push.
    virtual bool ResetRigInput(uint32_t input) = 0;
    virtual void CommitRigInputs() = 0;
    /// Starts or answers query \p sensor. True with a result fills
    /// \p result (of the sensor result slot's type) and \p confidence; the
    /// answer lands in the slot on the next tick. False means no answer.
    virtual bool QuerySensor(uint32_t sensor, Value *result,
                             float *confidence) = 0;
    /// Event output \p output fired, with its payload slots' values.
    virtual void EmitEvent(uint32_t output, const Value *payload,
                           size_t payloadCount) = 0;
    /// Capsule locomotion: desired velocity (character space, metres per
    /// second) for this tick of \p dt seconds.
    virtual void MoveCapsule(const float velocity[3], float dt) = 0;
};

struct SlotMeta {
    uint64_t tick = 0;     // tick it was last written; 0 before any write
    float confidence = 1;
    uint32_t source = kNone; // writer: source index for channel slots
};

/// One recorded input, for replay, rollback and golden tests.
struct InputEvent {
    enum class Kind : uint8_t { Input, Drag, Tap, SensorAnswer };
    Kind kind = Kind::Input;
    /// The tick that consumed it; for SensorAnswer the tick whose query
    /// took the answer (it lands in the slot one tick later).
    uint64_t tick = 0;
    uint32_t index = 0;  // channel, rig input, tap or sensor
    uint32_t source = 0; // Input: source; Drag: held (0 or 1)
    float confidence = 1;
    Value value;
};

class Brain {
public:
    ~Brain();
    Brain(const Brain &) = delete;
    Brain &operator=(const Brain &) = delete;

    /// Binds \p program's ops to the registry and builds the instance at
    /// its start state (slots at initial values, machines at initial
    /// states with their enter outputs pending for the first tick).
    /// \p seed replaces Program::seed when \p useSeed. Null with the
    /// reason when the program fails ValidateProgram or names an op the
    /// registry lacks. \p host may be null: rig writes, events and
    /// queries are then dropped.
    static std::unique_ptr<Brain> Create(std::shared_ptr<const Program> program,
                                         Host *host, std::string *error);
    static std::unique_ptr<Brain> Create(std::shared_ptr<const Program> program,
                                         Host *host, uint64_t seed,
                                         std::string *error);

    const Program &GetProgram() const;

    /// Source \p source writes In channel \p channel; sampled at the next
    /// tick boundary. A later push from the same source to the same
    /// channel before the tick replaces the earlier one. False for a bad
    /// index, an Out channel, a disabled source or a type mismatch.
    bool PushInput(uint32_t channel, uint32_t source, const Value &value);

    /// A direct-manipulation drag on rig host input \p rigInput. While
    /// \p held, the dragged value replaces the brain's own write to that
    /// input; on release it blends back to the brain's value over
    /// Program::manipReleaseBlendTicks, then the override ends. The brain
    /// never reads dragged values; it sees only the held flag.
    bool PushDrag(uint32_t rigInput, const Value &value, bool held);

    /// Tap \p tap's value from the rig's last evaluation. Several feeds
    /// of one tap before a tick are reduced by the tap's rule (array taps).
    bool FeedTap(uint32_t tap, const Value &value);

    /// Links upstream source \p source to \p mind: on each tick this
    /// brain's In channels take \p mind's Out channels of the same label
    /// and type as pushes from \p source. Labels are matched here, once;
    /// false when the source is not marked upstream or no channel
    /// matches. The caller ticks \p mind first and keeps it alive. Null
    /// unlinks. Links are not part of a snapshot.
    bool SetUpstream(uint32_t source, const Brain *mind, std::string *error);

    /// Runs one fixed step of 1 / tickRate seconds.
    void Tick();

    uint64_t GetTick() const; // ticks run so far
    float GetDt() const;

    const Value &GetSlot(uint32_t slot) const;
    SlotMeta GetSlotMeta(uint32_t slot) const;
    /// The Out channel's published value as of the last tick.
    bool GetOutChannel(uint32_t channel, Value *value) const;
    /// kNone for a machine whose parent state is not active.
    uint32_t GetActiveState(uint32_t machine) const;
    /// True while a transition of \p machine is still cross-fading.
    bool IsBlending(uint32_t machine) const;
    /// Transitions taken during the last tick, in order.
    const std::vector<uint32_t> &GetFiredTransitions() const;
    /// The value last written to rig host input \p rigInput as a Value
    /// (Float, Bool, Int, Float3 or Quatf, as the brain held it before the
    /// host-kind conversion), for tests and debuggers. False when the
    /// input was never written or its last action was a reset.
    bool GetLastRigWrite(uint32_t rigInput, Value *value) const;

    /// The whole mutable state (tick, slots and meta, op state, machine
    /// state, blends, smoothing, pending inputs, drags), as bytes that
    /// are a pure function of that state. Returns the size needed;
    /// writes only when \p cap is large enough.
    size_t Snapshot(uint8_t *out, size_t cap) const;
    /// False, changing nothing, for bytes from another program or build.
    bool Restore(const uint8_t *in, size_t size);

    /// Input history: when recording, every input a tick consumes is
    /// appended. ReplayNextTick pushes the events recorded for the next
    /// tick; call it before each Tick to reproduce a run. A recording
    /// holds sensor answers but not "asked and got none", so replay with
    /// a null host or one that answers the same way. Restore leaves the
    /// recording alone: clear it, or filter by tick, after a rollback.
    void SetRecording(bool on);
    const std::vector<InputEvent> &GetRecording() const;
    void ClearRecording();
    /// Applies the events of \p events whose tick is GetTick() + 1.
    void ReplayNextTick(const std::vector<InputEvent> &events);

private:
    Brain();
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace brain

#endif
