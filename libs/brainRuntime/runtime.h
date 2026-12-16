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
/// that depends on addresses, no unordered iteration. A NaN the brain
/// computes is stored and sent as the one quiet NaN 0x7fc00000 (as a
/// double, 0x7ff8000000000000), whatever the CPU's own default NaN is.
///
/// Threads: one Brain is used from one thread at a time; separate Brains
/// share nothing mutable and may be created, ticked and destroyed on
/// different threads at once, the first Create of a process included
/// (the op registry locks itself). A Brain linked to an upstream mind
/// reads the mind inside its Tick: tick both on one thread, or keep the
/// mind still while the body ticks.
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
///     maxTransitionsPerTick per machine. There is no enter pulse: a
///     state's onEnter and onUpdate outputs are held while it is active,
///     and its onExit outputs are active on the tick it exits.
///  5. Commit pending slot writes, stamped with the tick; set the manip
///     held slot.
///  6. Write the rig: RigBindings, LayerDrives and Locomotion compute
///     their values (transition cross-fades, weights, smoothing, fades,
///     drag overrides and release blends), clips advance their time,
///     sync groups their phase, and inertializers hold their pulse; all
///     of it goes to Host::SetRigInput or ResetRigInput, with the resets
///     a Restore left pending; CommitRigInputs is then called once, and
///     only on a tick that set or reset at least one input. Drag releases
///     are reported. Events fire, open and close. Sensor queries go out.
///     Out channels publish their slots.
/// The host then evaluates the rig and feeds taps for the next tick.
///
/// Slot writers and merge rules: a slot's writers within one tick are, in
/// this fixed order, In channels (channel order), taps (tap order), sensor
/// answers (sensor order), slot writes (table order) and the manip held
/// flag. The first writer of a tick assigns the slot; every later writer
/// of the same tick combines with it by the slot's MergeRule (None
/// replaces; the compiler allows None only one writer). A merged slot's
/// confidence is the smallest of its writers' and its source is kNone
/// unless every writer named the same one. A channel writes its slot on
/// every tick, with its default when nobody pushed, so it is always the
/// first writer of its slot.
///
/// Values from outside must be finite: PushInput, PushDrag and FeedTap
/// refuse a value with a NaN or infinite float component, and a sensor
/// answer with one (or with such a confidence) is dropped.

#include "brainBinary/program.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace brain {

/// What an EmitEvent call says about its event. An event without a
/// window (OutputDef::windowTicks 0) only fires. An event with a window
/// opens when it triggers and closes windowTicks ticks later. Numbered
/// as the `phase` argument of brain_c's emit_event.
enum class EventPhase : uint8_t { Fire = 0, Open = 1, Close = 2 };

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
    /// Called once per tick, after its sets and resets, and only on a
    /// tick that made at least one.
    virtual void CommitRigInputs() = 0;
    /// Starts or answers query \p sensor. True with a result fills
    /// \p result (of the sensor result slot's type) and \p confidence; the
    /// answer lands in the slot on the next tick. False means no answer,
    /// and so does a result of another type or with a NaN or infinite
    /// component or confidence.
    virtual bool QuerySensor(uint32_t sensor, Value *result,
                             float *confidence) = 0;
    /// Event output \p output fired, opened or closed, with its payload
    /// slots' values as of this tick.
    virtual void EmitEvent(uint32_t output, EventPhase phase,
                           const Value *payload, size_t payloadCount) = 0;
    /// Capsule locomotion: desired velocity (character space, metres per
    /// second) for this tick of \p dt seconds.
    virtual void MoveCapsule(const float velocity[3], float dt) = 0;
    /// MoveCapsule with the index of the capsule Locomotion output it comes
    /// from, which is what the runtime calls, once per active capsule
    /// output in output order. The default forwards to MoveCapsule, so a
    /// host written before it existed is unchanged; a host with several
    /// capsule outputs overrides this one to tell them apart.
    virtual void MoveCapsuleOutput(uint32_t output, const float velocity[3],
                                   float dt)
    {
        (void)output;
        MoveCapsule(velocity, dt);
    }
    /// A drag on rig input \p rigInput was released on this tick:
    /// \p value is the last value it held and \p commit the program's
    /// ManipCommit, which says what the host should keep of it (none,
    /// or one of the DCC's commits). Called once per released input, in
    /// ascending input order, after CommitRigInputs and before
    /// EmitEvent. The brain itself keeps nothing: it blends the input
    /// back to its own value whatever \p commit is. Not pure, so a host
    /// written before it existed still builds; the default ignores it.
    virtual void OnDragReleased(uint32_t rigInput, const Value &value,
                                ManipCommit commit)
    {
        (void)rigInput;
        (void)value;
        (void)commit;
    }
};

struct SlotMeta {
    uint64_t tick = 0;     // tick it was last written; 0 before any write
    float confidence = 1;  // the smallest among the writers of that tick
    uint32_t source = kNone; // writer: source index for channel slots
};

/// One recorded input, for replay, rollback and golden tests.
struct InputEvent {
    enum class Kind : uint8_t { Input, Drag, Tap, SensorAnswer, SourceEnabled, Held };
    Kind kind = Kind::Input;
    /// The tick that consumed it; for SensorAnswer the tick whose query
    /// took the answer (it lands in the slot one tick later).
    uint64_t tick = 0;
    uint32_t index = 0;  // channel, rig input, tap, sensor or source
    /// Input: source; Drag, Held: held (0 or 1); SourceEnabled: enabled
    /// (0 or 1)
    uint32_t source = 0;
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
    /// states, whose onEnter and onUpdate outputs are active from the
    /// first tick).
    /// \p seed replaces Program::seed when \p useSeed. Null with the
    /// reason when the program fails ValidateProgram, names an op the
    /// registry lacks, does not fit the ops it names (arity, types,
    /// opStateWords other than the sum of their state words), or needs
    /// more memory than there is. \p host may be null: rig writes, events
    /// and queries are then dropped.
    static std::unique_ptr<Brain> Create(std::shared_ptr<const Program> program,
                                         Host *host, std::string *error);
    static std::unique_ptr<Brain> Create(std::shared_ptr<const Program> program,
                                         Host *host, uint64_t seed,
                                         std::string *error);

    const Program &GetProgram() const;

    /// Source \p source writes In channel \p channel; sampled at the next
    /// tick boundary. A later push from the same source to the same
    /// channel before the tick replaces the earlier one. False, changing
    /// nothing, for a bad index, an Out channel, a disabled source, a type
    /// mismatch or a value with a NaN or infinite component.
    bool PushInput(uint32_t channel, uint32_t source, const Value &value);

    /// Turns source \p source on or off (IntentSource brain:enabled); it
    /// starts as SourceDef::enabled. The next tick samples with the new
    /// setting: a disabled source takes no part in arbitration, its
    /// upstream link is not read, PushInput from it returns false, and
    /// what it pushed since the last tick is dropped. Part of a snapshot
    /// and of a recording. False for a bad index.
    bool SetSourceEnabled(uint32_t source, bool enabled);
    /// False for a bad index.
    bool GetSourceEnabled(uint32_t source) const;

    /// A direct-manipulation drag on rig host input \p rigInput. While
    /// \p held, the dragged value replaces the brain's own write to that
    /// input; on release it blends back to the brain's value over
    /// Program::manipReleaseBlendTicks, then the override ends. The brain
    /// never reads dragged values; it sees only the held flag. False,
    /// changing nothing, for a held value that the input's host kind
    /// cannot take or that has a NaN or infinite component, and for a
    /// release of an input with no drag behind it that no output targets.
    bool PushDrag(uint32_t rigInput, const Value &value, bool held);

    /// Marks rig host input \p rigInput held, or no longer held, from
    /// outside the brain: for a host that applies a manipulation itself
    /// (a DCC that keys the dragged value) and only wants the brain to
    /// know. Sampled at the next tick boundary, like PushDrag; a later
    /// call before the tick replaces an earlier one. While held, the input
    /// counts toward the manip held flag and GetHeldRigInputs, exactly as
    /// a held drag does; nothing else changes: the brain's own write to
    /// the input still goes out, pauseWhileHeld does not pause it, and no
    /// release is reported. Independent of PushDrag on the same input.
    /// Part of a snapshot and of a recording (InputEvent::Kind::Held).
    /// False, changing nothing, only for kNone.
    bool SetHeld(uint32_t rigInput, bool held);

    /// The rig host inputs a drag or SetHeld is holding as of the last
    /// tick, in ascending order: the ones behind the manip held flag.
    /// Returns their number and writes at most \p cap of them to \p out.
    size_t GetHeldRigInputs(uint32_t *out, size_t cap) const;

    /// Tap \p tap's value from the rig's last evaluation. Several feeds
    /// of one tap before a tick are reduced by the tap's rule (array taps).
    /// False, changing nothing, for a bad index, a value not of the tap
    /// slot's type, or one with a NaN or infinite component.
    bool FeedTap(uint32_t tap, const Value &value);

    /// Links upstream source \p source to \p mind: on each tick this
    /// brain's In channels take \p mind's Out channels of the same label
    /// and type as pushes from \p source. Labels are matched here, once;
    /// false when the source is not marked upstream or no channel
    /// matches. The caller ticks \p mind first. Null unlinks. Links are
    /// not part of a snapshot.
    ///
    /// LIFETIME: this brain keeps a plain pointer to \p mind and reads it
    /// on every Tick. The caller must keep \p mind alive until this brain
    /// is destroyed or the source is unlinked (SetUpstream(source,
    /// nullptr, ...)); destroying the mind first and ticking this brain is
    /// a use after free. brain_c holds the mind for its caller.
    bool SetUpstream(uint32_t source, const Brain *mind, std::string *error);

    /// Runs one fixed step of 1 / tickRate seconds.
    void Tick();

    uint64_t GetTick() const; // ticks run so far
    float GetDt() const;
    /// The seed the instance was created with (Program::seed unless Create
    /// was given another): what its random ops draw from, and part of what
    /// a snapshot must match to restore.
    uint64_t GetSeed() const;

    const Value &GetSlot(uint32_t slot) const;
    SlotMeta GetSlotMeta(uint32_t slot) const;
    /// The Out channel's published value as of the last tick, in the
    /// channel's type: an Event channel over a Bool slot gives an Event.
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
    /// The time of LayerDrive \p output's clip as of the last tick, in
    /// seconds, exactly as the brain keeps it (the host input may be a
    /// float). False for an output without a clip and while the clip is
    /// not playing.
    bool GetClipTime(uint32_t output, double *seconds) const;

    /// The whole mutable state (tick, slots and meta, op state, machine
    /// state, blends, smoothing, fades, event windows, source enables,
    /// pending inputs, drags), as bytes that are a pure function of that
    /// state. Returns the size needed; writes only when \p cap is large
    /// enough.
    size_t Snapshot(uint8_t *out, size_t cap) const;
    /// An upper bound of Snapshot's size over every state this instance
    /// can be in while at most \p dragOnlyInputs rig inputs that no output
    /// of the program writes are dragged, blending back from a drag or
    /// held by SetHeld (PushDrag or SetHeld on such an input adds one
    /// entry to the state until its release blend ends and its hold is
    /// cleared). A constant of the instance, so a rollback
    /// buffer can be sized once; the parts of a snapshot that vary are
    /// the transitions fired in the last tick (at most the sum of the
    /// reachable machines' maxTransitionsPerTick), the pushes pending for
    /// the next tick (at most one per In channel and source) and those
    /// drag-only inputs. A host that lets any rig input be dragged passes
    /// the rig's host input count. Saturates at SIZE_MAX.
    size_t GetSnapshotMaxSize(size_t dragOnlyInputs) const;
    /// False, changing nothing, for bytes from another program (one whose
    /// content differs at all, even with tables of the same sizes),
    /// another seed or another snapshot layout, and for damaged bytes or
    /// a state the program cannot be in.
    ///
    /// The rig after a Restore: the brain's state is the snapshot's, but
    /// the host still holds what the abandoned ticks wrote. Restore makes
    /// no Host call. Every rig input the state before the Restore had
    /// set and the restored state has not is queued for a reset
    /// (GetPendingRigResets); the next Tick issues those resets, in
    /// ascending input order merged with its own writes, skipping an
    /// input the tick itself sets or resets, and commits. Every input the
    /// restored state has set is written again by that Tick, as every
    /// tick writes every input the brain holds. So after the first Tick
    /// following a Restore the rig's inputs are what they would be had
    /// the abandoned ticks never run. A host that evaluates the rig
    /// before that Tick resets the queued inputs itself.
    bool Restore(const uint8_t *in, size_t size);
    /// The inputs waiting for the reset described at Restore, ascending.
    /// Not part of a snapshot; a second Restore before a Tick adds to
    /// them, and the next Tick empties them.
    const std::vector<uint32_t> &GetPendingRigResets() const;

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
    /// Create's key to the constructor: nothing else can make one.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// For Create, which reaches it through std::make_unique.
    explicit Brain(_FactoryTag);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace brain

#endif
