#ifndef USDBRAIN_GODOT_CORE_CHARACTER_CORE_H
#define USDBRAIN_GODOT_CORE_CHARACTER_CORE_H

/// One character: a brain_instance, its rig, the fixed-step clock, the
/// channel bindings and the last two poses. The Godot node is a thin shell
/// around this; everything here runs without the engine. No Godot header.
///
/// One step (Step), in order:
///   1. held inputs (SetHeldInput) are pushed, then every binding's value
///      (InputBindings::PushStep), then EngineHooks::BeforeTick pushes the
///      engine's own (root motion write-back);
///   2. brain_tick: move_capsule and query_sensor go to EngineHooks as they
///      arrive, rig writes go to the RigBackend and are recorded, events are
///      queued (the brain must not be called back from inside its tick);
///   3. the rig evaluates; on success every tap is fed for the next tick;
///   4. the previous pose becomes the current one's predecessor and the
///      current pose is read from the rig;
///   5. queued events go to EngineHooks::OnEvent in arrival order;
///   6. EngineHooks::AfterStep (the engine moves its body here).
///
/// After the first steps have grown the event queue, a step allocates
/// nothing in this code; the rig backend may (RigRuntime::ReadJointPoses).

#include "brain_c.h"
#include "core/fixed_step.h"
#include "core/input_bindings.h"
#include "core/program_info.h"
#include "core/rig_runtime.h"
#include "core/values.h"
#include "core/xform.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace usdbrain {

class CharacterCore;

/// The engine side of a character. Every method has a do-nothing default.
/// MoveCapsule, QuerySensor and DragReleased are called from inside
/// brain_tick and must not call into the brain (push, tick, snapshot...).
class EngineHooks {
public:
    virtual ~EngineHooks();
    /// Step 1, after held inputs and bindings: push engine-side channels.
    virtual void BeforeTick(CharacterCore &core);
    /// Inside brain_tick: the capsule's desired velocity in character
    /// space (m/s) for a tick of \p dt seconds.
    virtual void MoveCapsule(const float velocity[3], float dt);
    /// Inside brain_tick: answer sensor \p sensor. \p result arrives as
    /// the zero of the sensor's result type and \p confidence as 1.
    /// Return false for no answer.
    virtual bool QuerySensor(uint32_t sensor, brain_value *result, float *confidence);
    /// Inside brain_tick: a drag on \p rigInput was released.
    virtual void DragReleased(uint32_t rigInput, const brain_value &value, uint8_t commit);
    /// Step 5: an event output fired, opened or closed (brain_event_phase).
    virtual void OnEvent(uint32_t output, uint8_t phase, const brain_value *payload,
                         size_t payloadCount);
    /// Step 6: the step is done.
    virtual void AfterStep(CharacterCore &core);
};

class CharacterCore {
private:
    /// Passkey: only the factory can name it, so only Create constructs.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// Use Create.
    explicit CharacterCore(_FactoryTag) {}

    /// Creates the brain_instance over \p program with \p seed. \p rig may
    /// be null only for a program compiled against no rig; otherwise the
    /// rig must pass the program's pin check (a RigRuntime is checked with
    /// CheckProgram and its taps bound here). \p hooks is borrowed and may
    /// be null. Null with the reason in \p error.
    static std::unique_ptr<CharacterCore>
    Create(std::shared_ptr<const ProgramInfo> program, std::unique_ptr<RigBackend> rig,
           EngineHooks *hooks, uint64_t seed, std::string *error);

    ~CharacterCore();
    CharacterCore(const CharacterCore &) = delete;
    CharacterCore &operator=(const CharacterCore &) = delete;

    brain_instance *GetBrain() const { return _brain; }
    const ProgramInfo &GetProgram() const { return *_program; }
    const std::shared_ptr<const ProgramInfo> &GetProgramPtr() const { return _program; }
    RigBackend *GetRig() const { return _rig.get(); }
    FixedStepClock &GetClock() { return _clock; }
    const FixedStepClock &GetClock() const { return _clock; }
    InputBindings &GetBindings() { return _bindings; }
    void SetHooks(EngineHooks *hooks) { _hooks = hooks; }

    /// How the rig's asset space maps to the engine's; re-reads the
    /// current pose into both buffers.
    void SetRigSpace(const RigSpace &space);
    const RigSpace &GetRigSpace() const { return _space; }

    /// brain_push_input_from: queued for the next tick only.
    bool PushInput(uint32_t channel, uint32_t source, const brain_value &value);
    /// A value pushed again at the start of every step until cleared, for
    /// inputs held across steps. False for an Out channel, a bad index or
    /// a value of the wrong type (checked against the program at once).
    bool SetHeldInput(uint32_t channel, uint32_t source, const brain_value &value);
    bool ClearHeldInput(uint32_t channel, uint32_t source);
    void ClearHeldInputs();

    /// Feeds \p deltaSeconds to the clock (after latching this frame's
    /// binding samples) and runs the steps that are due. Returns how many
    /// ran; stops early if the instance fails.
    uint32_t Advance(double deltaSeconds);
    /// One fixed step regardless of the clock, as in a rollback
    /// resimulation. False when the instance is failed (nothing ran).
    bool Step();

    /// Joint poses of the last two steps, GetJointCount entries each.
    size_t GetJointCount() const { return _current.size(); }
    const Xform *GetPreviousPose() const { return _previous.data(); }
    const Xform *GetCurrentPose() const { return _current.data(); }
    /// The pose of joint \p joint at \p alpha between the last two steps.
    Xform InterpolateJoint(size_t joint, float alpha) const;

    /// The value the brain last sent to rig input \p input as it was sent
    /// (host kind and bytes), or false when it never sent one or the
    /// last action was a reset.
    bool GetRigInputValue(uint32_t input, uint8_t *hostKind, const void **data) const;

    /// brain_snapshot into \p out (resized to fit). 0 on a failed instance.
    size_t Snapshot(std::vector<uint8_t> *out) const;
    /// brain_restore; on success the rig inputs brain_pending_rig_resets
    /// lists are reset on the rig and committed at once (docs/c-api.md,
    /// "The rig after a restore"), the previous pose is set to the current
    /// one so no interpolation spans the rollback, and queued events are
    /// dropped. Held inputs (SetHeldInput) and binding latches are the
    /// engine's and are left as they are. False, changing nothing, when
    /// the library refuses the bytes.
    bool Restore(const uint8_t *bytes, size_t size);
    /// The rig inputs the last Restore reset.
    const std::vector<uint32_t> &GetLastRestoreResets() const { return _resets; }

    bool IsFailed() const;
    /// brain_last_error while failed, else the rig's last error.
    std::string GetLastError() const;
    uint64_t GetTickCount() const;
    /// Rig evaluations that failed since creation.
    uint64_t GetRigFailures() const { return _rigFailures; }
    /// Times the event queue had to grow inside a tick. It is sized for
    /// two calls per event output and 8 payload values each at creation
    /// (brain_c does not report payload sizes), grows on the step that
    /// needs more, and keeps that capacity.
    uint64_t GetQueueGrowths() const { return _queueGrowths; }

private:
    struct QueuedEvent {
        uint32_t output;
        uint8_t phase;
        uint32_t first;
        uint32_t count;
    };
    struct Held {
        uint32_t channel;
        uint32_t source;
        brain_value value;
    };
    struct RigValue {
        uint8_t kind = 0xff; // 0xff: none
        alignas(8) uint8_t bytes[kMaxHostValueBytes];
    };

    static int BRAIN_C_CALL CSetRigInput(void *ctx, uint32_t input, uint8_t hostKind,
                                         const void *value);
    static int BRAIN_C_CALL CResetRigInput(void *ctx, uint32_t input);
    static void BRAIN_C_CALL CCommitRigInputs(void *ctx);
    static int BRAIN_C_CALL CQuerySensor(void *ctx, uint32_t sensor, brain_value *result,
                                         float *confidence);
    static void BRAIN_C_CALL CEmitEvent(void *ctx, uint32_t event, uint8_t phase,
                                        const brain_value *payload, size_t payloadCount);
    static void BRAIN_C_CALL CMoveCapsule(void *ctx, const float velocity[3], float dt);
    static void BRAIN_C_CALL CDragReleased(void *ctx, uint32_t rigInput,
                                           const brain_value *value, uint8_t commit);

    void CapturePose();

    std::shared_ptr<const ProgramInfo> _program;
    std::unique_ptr<RigBackend> _rig;
    EngineHooks *_hooks = nullptr;
    brain_instance *_brain = nullptr;
    FixedStepClock _clock;
    InputBindings _bindings;
    RigSpace _space;
    std::vector<Held> _held;
    std::vector<RigValue> _rigValues;
    std::vector<Xform> _previous, _current;
    std::vector<QueuedEvent> _events;
    std::vector<brain_value> _payloads;
    std::vector<uint32_t> _resets;
    uint64_t _rigFailures = 0;
    uint64_t _queueGrowths = 0;
};

} // namespace usdbrain

#endif
