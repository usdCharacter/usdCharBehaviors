#ifndef USDBRAIN_GODOT_BRAIN_CHARACTER_H
#define USDBRAIN_GODOT_BRAIN_CHARACTER_H

/// BrainCharacter: one character's brain and rig in a scene. It owns a
/// usdbrain::CharacterCore (a brain_instance over the BrainProgram, a
/// rigExec reader over the RigProgram) and is the channel adapter, tick
/// driver, root motion bridge, event bridge and world query bridge.
/// BrainPoseModifier3D is the pose bridge; BrainProgram and RigProgram
/// are the importer's resources.
///
/// Tick driver. In _physics_process (auto_tick), the bound InputMap
/// actions are sampled once, then the physics delta goes to a fixed-step
/// accumulator at the program's tick rate (brain_program_tick_rate), which
/// runs zero or more whole steps: the physics rate need not equal the tick
/// rate. A spike runs at most max_steps_per_frame steps; the excess whole
/// steps are dropped and counted in dropped_steps. Each step: held and
/// bound inputs are pushed, then the Position/Velocity write-back; brain_tick
/// (capsule, rig writes, events queued, sensors answered); the rig
/// evaluates and the taps are fed for the next tick; the joint poses of the
/// step are kept beside the previous step's; queued events are emitted as
/// signals; the capsule velocity is applied with move_and_slide().
///
/// Interpolation. Render frames show the pose between the previous and the
/// current step at get_interpolation_alpha(): the accumulator's pending
/// fraction of a step plus Godot's physics interpolation fraction of the
/// current physics frame, divided by the step, clamped to [0, 1]. The
/// shown pose is therefore up to one step behind the newest step, which is
/// the price of a smooth pose at any frame rate.
///
/// Threads and determinism. Use a BrainCharacter from the main thread
/// only. Its brain is deterministic for the same program, seed and per-tick
/// inputs; what the engine feeds back (physics positions, sensor answers)
/// is as deterministic as Godot's physics. Signals and callbacks fire on
/// the thread that steps.

#include "core/character_core.h"
#include "godot/brain_program.h"
#include "godot/rig_program.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/physics_shape_query_parameters3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/string_name.hpp>

#include <godot_cpp/variant/variant.hpp>

#include <memory>
#include <vector>

namespace godot {

class CharacterBody3D;
class PhysicsDirectSpaceState3D;
class Skeleton3D;

class BrainCharacter : public Node3D {
    GDCLASS(BrainCharacter, Node3D)

public:
    /// How bind_action samples an InputMap action (usdbrain::BindMode).
    enum BindMode {
        BIND_AUTO = -1, ///< from the channel's type: Bool -> BUTTON, Event -> PRESS, Float -> STRENGTH
        BIND_BUTTON = 0,
        BIND_PRESS = 1,
        BIND_STRENGTH = 2,
        BIND_AXIS = 3,
        BIND_VECTOR = 4,
    };
    enum UpAxis {
        UP_Y = 0,
        UP_Z = 1,
    };

    BrainCharacter();
    ~BrainCharacter() override;

    // Resources and setup.
    void set_brain_program(const Ref<BrainProgram> &program);
    Ref<BrainProgram> get_brain_program() const { return _brainProgram; }
    void set_rig_program(const Ref<RigProgram> &rig);
    Ref<RigProgram> get_rig_program() const { return _rigProgram; }
    void set_seed(int64_t seed);
    int64_t get_seed() const { return _seed; }
    void set_skeleton_path(const NodePath &path);
    NodePath get_skeleton_path() const { return _skeletonPath; }
    void set_body_path(const NodePath &path);
    NodePath get_body_path() const { return _bodyPath; }
    void set_auto_tick(bool on) { _autoTick = on; }
    bool get_auto_tick() const { return _autoTick; }
    void set_max_steps_per_frame(int64_t steps);
    int64_t get_max_steps_per_frame() const { return _maxSteps; }
    void set_rig_up_axis(UpAxis axis);
    UpAxis get_rig_up_axis() const { return _upAxis; }
    void set_rig_meters_per_unit(double meters);
    double get_rig_meters_per_unit() const { return _metersPerUnit; }

    // Root motion bridge.
    void set_position_channel(const StringName &name);
    StringName get_position_channel() const { return _positionChannelName; }
    void set_velocity_channel(const StringName &name);
    StringName get_velocity_channel() const { return _velocityChannelName; }
    void set_root_motion_source(int64_t source) { _rootSource = source; }
    int64_t get_root_motion_source() const { return _rootSource; }
    void set_apply_gravity(bool on) { _applyGravity = on; }
    bool get_apply_gravity() const { return _applyGravity; }

    // World query bridge.
    void set_sensor_tag_layers(const Dictionary &layers);
    Dictionary get_sensor_tag_layers() const { return _tagLayers; }
    void set_sensor_tag_groups(const Dictionary &groups);
    Dictionary get_sensor_tag_groups() const { return _tagGroups; }
    void set_sensor_default_mask(int64_t mask);
    int64_t get_sensor_default_mask() const { return _defaultMask; }
    void set_sensor_handler(const Callable &handler) { _sensorHandler = handler; }
    Callable get_sensor_handler() const { return _sensorHandler; }

    // Event bridge.
    void set_emit_event_signals(bool on);
    bool get_emit_event_signals() const { return _eventSignals; }

    /// Creates the brain and the rig from the two resources; called on
    /// _ready and whenever a resource or the seed changes inside the tree.
    /// False with the reason in get_last_error() and brain_failed emitted.
    bool rebind();
    void unbind();
    bool is_bound() const { return bool(_core); }

    // Channel adapter.
    /// Channel and source indices by name (-1 for none); push_input and the
    /// other calls accept a name or an index and resolve a name through a
    /// table built at bind, never by searching the program per call.
    int64_t channel_index(const StringName &name) const;
    int64_t source_index(const StringName &name) const;
    /// Pushes \p value to an In channel for the next tick only (from
    /// \p source, a name or an index). False for an unknown channel or
    /// source, an Out channel, a disabled source, or a value that does not
    /// convert to the channel's type.
    bool push_input(const Variant &channel, const Variant &value, const Variant &source);
    /// Holds \p value on the channel: pushed again on every step until
    /// clear_input.
    bool set_input(const Variant &channel, const Variant &value, const Variant &source);
    bool clear_input(const Variant &channel, const Variant &source);
    /// Binds InputMap action \p action to \p channel, sampled in the fixed
    /// step (mode BIND_AUTO picks from the channel's type).
    bool bind_action(const StringName &action, const Variant &channel, int64_t mode,
                     const Variant &source);
    /// A Float channel from Input.get_axis(negative, positive).
    bool bind_axis(const StringName &negative, const StringName &positive,
                   const Variant &channel, const Variant &source);
    /// A Float2 channel from Input.get_vector(negative_x, positive_x,
    /// negative_y, positive_y, deadzone); a negative deadzone takes the
    /// average of the four actions' InputMap deadzones, as get_vector does.
    bool bind_vector(const StringName &negative_x, const StringName &positive_x,
                     const StringName &negative_y, const StringName &positive_y,
                     const Variant &channel, double deadzone, const Variant &source);
    /// Drops the bindings of \p channel; returns how many there were.
    int64_t unbind_channel(const Variant &channel);
    bool set_source_enabled(const Variant &source, bool enabled);
    bool is_source_enabled(const Variant &source) const;
    /// Direct manipulation: a held drag of rig input \p rig_input (a host
    /// input path or an index) to \p value, or its release (held false).
    bool push_drag(const Variant &rig_input, const Variant &value, bool held);
    int64_t find_rig_input(const String &name) const;

    // Reading the brain.
    Variant get_out_channel(const Variant &channel) const;
    Variant get_slot(const Variant &slot) const;
    /// The active state's name of \p machine (a name or an index); "" when
    /// it is not running.
    String get_active_state(const Variant &machine) const;
    int64_t get_tick_count() const;
    int64_t get_dropped_steps() const;
    bool is_failed() const;
    String get_last_error() const;

    // Tick driver.
    /// Runs the steps \p delta seconds make due (as _physics_process does,
    /// including the action sampling); returns how many ran.
    int64_t advance(double delta);
    /// One step now, ignoring the accumulator (rollback resimulation).
    bool step();
    double get_interpolation_alpha() const;
    /// Seconds per step (1 / the program's tick rate).
    double get_step_seconds() const;

    // Rollback.
    PackedByteArray snapshot() const;
    /// brain_restore; on success the rig inputs brain_pending_rig_resets
    /// lists are reset on the rig at once, as docs/c-api.md prescribes.
    bool restore(const PackedByteArray &bytes);
    /// The rig inputs the last successful restore reset.
    PackedInt32Array get_last_restore_resets() const;

    // Pose bridge support.
    PackedStringArray get_joint_paths() const;
    int64_t get_joint_count() const;
    /// Joint \p joint in the rig's asset space (the skeleton's space),
    /// interpolated at get_interpolation_alpha() or the newest step's.
    Transform3D get_joint_transform(int64_t joint, bool interpolated) const;
    /// Bumped on every bind; a pose modifier remaps its bones when it moves.
    uint64_t get_bind_version() const { return _bindVersion; }
    const usdbrain::CharacterCore *get_core() const { return _core.get(); }

    // Debug (read-only, computed on request, never on the step).
    Dictionary get_debug_active_states() const;
    Dictionary get_debug_slots() const;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    class Hooks;
    friend class Hooks;

    uint32_t _resolve(const Variant &which, const HashMap<StringName, uint32_t> &names,
                      size_t count) const;
    uint32_t _channel(const Variant &channel) const;
    uint32_t _source(const Variant &source) const;
    void _sample_actions();
    void _report(const String &message);
    CharacterBody3D *_body() const;
    void _ensure_pose_modifier();
    void _rebind_if_inside();

    // Engine hooks (called by Hooks).
    void _before_tick(usdbrain::CharacterCore &core);
    void _move_capsule(const float velocity[3], float dt);
    bool _query_sensor(uint32_t sensor, brain_value *result, float *confidence);
    void _on_event(uint32_t output, uint8_t phase, const brain_value *payload, size_t count);
    void _after_step(usdbrain::CharacterCore &core);

    Ref<BrainProgram> _brainProgram;
    Ref<RigProgram> _rigProgram;
    int64_t _seed = -1;
    NodePath _skeletonPath;
    NodePath _bodyPath;
    bool _autoTick = true;
    int64_t _maxSteps = 8;
    UpAxis _upAxis = UP_Y;
    double _metersPerUnit = 1.0;
    StringName _positionChannelName = "Position";
    StringName _velocityChannelName = "Velocity";
    int64_t _rootSource = 0;
    bool _applyGravity = false;
    Dictionary _tagLayers;
    Dictionary _tagGroups;
    int64_t _defaultMask = 0xffffffff;
    Callable _sensorHandler;
    bool _eventSignals = false;

    std::unique_ptr<Hooks> _hooks;
    std::unique_ptr<usdbrain::CharacterCore> _core;
    uint64_t _bindVersion = 0;
    String _lastError;

    // Built at bind.
    HashMap<StringName, uint32_t> _channelNames, _sourceNames, _slotNames, _machineNames,
        _rigInputNames;
    std::vector<StringName> _outputNames;   // per output, for brain_event
    std::vector<StringName> _eventSignalNames; // per output, "" for non-events
    /// A binding as the script asked for it, re-applied on every rebind.
    struct BindingSpec {
        StringName actions[4];
        Variant channel;
        Variant source;
        int64_t mode = 0;
        double deadzone = 0.5;
    };
    std::vector<BindingSpec> _bindingSpecs;
    void _remember(const BindingSpec &spec) { _bindingSpecs.push_back(spec); }
    struct ActionRef {
        StringName name;
        uint32_t index;
    };
    std::vector<ActionRef> _actions; // interned actions, sampled each frame
    uint32_t _positionChannel = BRAIN_NONE, _velocityChannel = BRAIN_NONE;
    struct SensorBind {
        int64_t mask = 0xffffffff;
        std::vector<StringName> groups;
    };
    std::vector<SensorBind> _sensors;
    Ref<PhysicsRayQueryParameters3D> _rayQuery;
    Ref<PhysicsShapeQueryParameters3D> _shapeQuery;
    Ref<SphereShape3D> _sphere;

    // Root motion of the step being run.
    bool _capsulePending = false;
    float _capsuleVelocity[3] = {0, 0, 0};
    float _capsuleDt = 0;
};

} // namespace godot

VARIANT_ENUM_CAST(BrainCharacter::BindMode);
VARIANT_ENUM_CAST(BrainCharacter::UpAxis);

#endif
