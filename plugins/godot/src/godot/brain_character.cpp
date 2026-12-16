#include "godot/brain_character.h"

#include "core/values.h"
#include "godot/brain_pose_modifier.h"
#include "godot/variant_convert.h"

#include <godot_cpp/classes/character_body3d.hpp>
#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/navigation_server3d.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>
#include <cstring>

using namespace usdbrain;

namespace godot {

/// The engine side of the core, forwarding to the node.
class BrainCharacter::Hooks final : public EngineHooks {
public:
    explicit Hooks(BrainCharacter *owner) : _owner(owner) {}
    void BeforeTick(CharacterCore &core) override { _owner->_before_tick(core); }
    void MoveCapsule(const float velocity[3], float dt) override
    {
        _owner->_move_capsule(velocity, dt);
    }
    bool QuerySensor(uint32_t sensor, brain_value *result, float *confidence) override
    {
        return _owner->_query_sensor(sensor, result, confidence);
    }
    void OnEvent(uint32_t output, uint8_t phase, const brain_value *payload,
                 size_t count) override
    {
        _owner->_on_event(output, phase, payload, count);
    }
    void AfterStep(CharacterCore &core) override { _owner->_after_step(core); }

private:
    BrainCharacter *_owner;
};

BrainCharacter::BrainCharacter() : _hooks(std::make_unique<Hooks>(this))
{
}

BrainCharacter::~BrainCharacter() = default;

void
BrainCharacter::_notification(int what)
{
    switch (what) {
    case NOTIFICATION_READY:
        if (Engine::get_singleton()->is_editor_hint())
            return;
        if (!_core && _brainProgram.is_valid())
            rebind();
        set_physics_process(true);
        break;
    case NOTIFICATION_PHYSICS_PROCESS:
        if (_autoTick && _core)
            advance(get_physics_process_delta_time());
        break;
    default:
        break;
    }
}

// --- Properties -----------------------------------------------------------

void
BrainCharacter::set_brain_program(const Ref<BrainProgram> &program)
{
    _brainProgram = program;
    _rebind_if_inside();
}

void
BrainCharacter::set_rig_program(const Ref<RigProgram> &rig)
{
    _rigProgram = rig;
    _rebind_if_inside();
}

void
BrainCharacter::set_seed(int64_t seed)
{
    _seed = seed;
    _rebind_if_inside();
}

void
BrainCharacter::set_skeleton_path(const NodePath &path)
{
    _skeletonPath = path;
    if (is_inside_tree() && _core)
        _ensure_pose_modifier();
}

void
BrainCharacter::set_body_path(const NodePath &path)
{
    _bodyPath = path;
}

void
BrainCharacter::set_max_steps_per_frame(int64_t steps)
{
    _maxSteps = steps < 0 ? 0 : steps;
    if (_core)
        _core->GetClock().SetMaxStepsPerFrame(uint32_t(_maxSteps));
}

void
BrainCharacter::set_rig_up_axis(UpAxis axis)
{
    _upAxis = axis;
    if (_core)
        _core->SetRigSpace(RigSpace{_upAxis == UP_Z ? usdbrain::UpAxis::Z : usdbrain::UpAxis::Y,
                                    _metersPerUnit});
}

void
BrainCharacter::set_rig_meters_per_unit(double meters)
{
    _metersPerUnit = meters > 0.0 ? meters : 1.0;
    set_rig_up_axis(_upAxis);
}

void
BrainCharacter::set_position_channel(const StringName &name)
{
    _positionChannelName = name;
    _positionChannel = _core ? _core->GetProgram().FindChannel(ToStd(String(name))) : BRAIN_NONE;
}

void
BrainCharacter::set_velocity_channel(const StringName &name)
{
    _velocityChannelName = name;
    _velocityChannel = _core ? _core->GetProgram().FindChannel(ToStd(String(name))) : BRAIN_NONE;
}

void
BrainCharacter::set_sensor_tag_layers(const Dictionary &layers)
{
    _tagLayers = layers;
    _rebind_if_inside();
}

void
BrainCharacter::set_sensor_tag_groups(const Dictionary &groups)
{
    _tagGroups = groups;
    _rebind_if_inside();
}

void
BrainCharacter::set_sensor_default_mask(int64_t mask)
{
    _defaultMask = mask;
    _rebind_if_inside();
}

void
BrainCharacter::set_emit_event_signals(bool on)
{
    _eventSignals = on;
    _rebind_if_inside();
}

void
BrainCharacter::_rebind_if_inside()
{
    if (is_inside_tree() && is_node_ready() && !Engine::get_singleton()->is_editor_hint())
        rebind();
}

// --- Binding --------------------------------------------------------------

void
BrainCharacter::_report(const String &message)
{
    _lastError = message;
    UtilityFunctions::push_error("BrainCharacter ", get_name(), ": ", message);
    emit_signal("brain_failed", message);
}

void
BrainCharacter::unbind()
{
    _core.reset();
    _channelNames.clear();
    _sourceNames.clear();
    _slotNames.clear();
    _machineNames.clear();
    _rigInputNames.clear();
    _outputNames.clear();
    _eventSignalNames.clear();
    _actions.clear();
    _sensors.clear();
    _positionChannel = _velocityChannel = BRAIN_NONE;
    _capsulePending = false;
}

bool
BrainCharacter::rebind()
{
    unbind();
    ++_bindVersion;
    _lastError = String();
    if (_brainProgram.is_null()) {
        _report("no brain_program is set");
        return false;
    }
    if (!_brainProgram->is_valid()) {
        _report("the brain_program was refused: " + _brainProgram->get_load_error());
        return false;
    }
    const std::shared_ptr<const ProgramInfo> &program = _brainProgram->get_info();

    // The rig: the rig_program property, else the .rigexec the importer
    // paired with the program.
    Ref<RigProgram> rigProgram = _rigProgram;
    if (rigProgram.is_null() && !_brainProgram->get_rig_path().is_empty()) {
        const String path = _brainProgram->get_rig_path();
        Ref<Resource> loaded = ResourceLoader::get_singleton()->load(path);
        rigProgram = loaded;
        if (rigProgram.is_null() && FileAccess::file_exists(path))
            rigProgram = RigProgram::from_bytes(FileAccess::get_file_as_bytes(path));
    }
    std::unique_ptr<RigRuntime> rig;
    if (rigProgram.is_valid()) {
        std::string error;
        rig = rigProgram->open_runtime(&error);
        if (!rig) {
            _report("the rig_program was refused: " + ToGodot(error));
            return false;
        }
        for (size_t i = 0; i < rig->GetInputCount(); ++i)
            _rigInputNames.insert(StringName(ToGodot(rig->GetInputName(i))), uint32_t(i));
    } else if (!program->IsRigless()) {
        _report("the brain was compiled against a rig; set rig_program to its .rigexec");
        return false;
    }

    const uint64_t seed = _seed < 0 ? program->GetSeed() : uint64_t(_seed);
    std::string error;
    _core = CharacterCore::Create(program, std::move(rig), _hooks.get(), seed, &error);
    if (!_core) {
        _rigInputNames.clear();
        _report(ToGodot(error));
        return false;
    }
    _core->GetClock().SetMaxStepsPerFrame(uint32_t(_maxSteps));
    _core->SetRigSpace(
        RigSpace{_upAxis == UP_Z ? usdbrain::UpAxis::Z : usdbrain::UpAxis::Y, _metersPerUnit});

    // Name tables, built once.
    const auto &channels = program->GetChannels();
    for (size_t i = 0; i < channels.size(); ++i)
        _channelNames.insert(StringName(ToGodot(channels[i].label)), uint32_t(i));
    const auto &sources = program->GetSources();
    for (size_t i = 0; i < sources.size(); ++i)
        _sourceNames.insert(StringName(ToGodot(sources[i])), uint32_t(i));
    const auto &slots = program->GetSlots();
    for (size_t i = 0; i < slots.size(); ++i)
        _slotNames.insert(StringName(ToGodot(slots[i].label)), uint32_t(i));
    const auto &machines = program->GetMachines();
    for (size_t i = 0; i < machines.size(); ++i)
        _machineNames.insert(StringName(ToGodot(machines[i])), uint32_t(i));
    const auto &outputs = program->GetOutputs();
    _outputNames.resize(outputs.size());
    _eventSignalNames.resize(outputs.size());
    for (size_t i = 0; i < outputs.size(); ++i) {
        _outputNames[i] = StringName(ToGodot(outputs[i].label));
        if (outputs[i].kind != BRAIN_OUTPUT_EVENT || !_eventSignals)
            continue;
        const String name = "event_" + ToGodot(outputs[i].label);
        _eventSignalNames[i] = StringName(name);
        if (!has_user_signal(name)) {
            Array args;
            Dictionary phase, payload;
            phase["name"] = "phase";
            phase["type"] = int64_t(Variant::INT);
            payload["name"] = "payload";
            payload["type"] = int64_t(Variant::ARRAY);
            args.push_back(phase);
            args.push_back(payload);
            add_user_signal(name, args);
        }
    }

    // Root motion write-back channels: In Float3 channels by name.
    const auto rootChannel = [&](const StringName &name) -> uint32_t {
        const uint32_t c = program->FindChannel(ToStd(String(name)));
        if (c == BRAIN_NONE || channels[c].out || channels[c].type != BRAIN_FLOAT3)
            return BRAIN_NONE;
        return c;
    };
    _positionChannel = rootChannel(_positionChannelName);
    _velocityChannel = rootChannel(_velocityChannelName);

    // Sensors: filter tags to collision masks and groups, once.
    const auto &sensors = program->GetSensors();
    _sensors.resize(sensors.size());
    for (size_t i = 0; i < sensors.size(); ++i) {
        SensorBind &bind = _sensors[i];
        int64_t mask = 0;
        bool mapped = false;
        for (const std::string &tag : sensors[i].filterTags) {
            const String key = ToGodot(tag);
            if (_tagLayers.has(key)) {
                mask |= int64_t(_tagLayers[key]);
                mapped = true;
            }
            if (_tagGroups.has(key))
                bind.groups.push_back(StringName(String(_tagGroups[key])));
        }
        bind.mask = mapped ? mask : _defaultMask;
    }
    _rayQuery.instantiate();
    _sphere.instantiate();
    _shapeQuery.instantiate();
    _shapeQuery->set_shape(_sphere);

    // Re-apply the bindings scripts made before this bind.
    {
        const std::vector<BindingSpec> kept = _bindingSpecs;
        _bindingSpecs.clear();
        for (const BindingSpec &spec : kept) {
            bool ok = false;
            if (spec.mode == BIND_AXIS)
                ok = bind_axis(spec.actions[0], spec.actions[1], spec.channel, spec.source);
            else if (spec.mode == BIND_VECTOR)
                ok = bind_vector(spec.actions[0], spec.actions[1], spec.actions[2],
                                 spec.actions[3], spec.channel, spec.deadzone, spec.source);
            else
                ok = bind_action(spec.actions[0], spec.channel, spec.mode, spec.source);
            if (!ok)
                UtilityFunctions::push_warning("BrainCharacter ", get_name(),
                                               ": a binding of ", spec.actions[0],
                                               " no longer applies after the rebind");
        }
    }

    _ensure_pose_modifier();
    return true;
}

void
BrainCharacter::_ensure_pose_modifier()
{
    if (_skeletonPath.is_empty())
        return;
    Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(get_node_or_null(_skeletonPath));
    if (!skeleton)
        return;
    for (int64_t i = 0; i < skeleton->get_child_count(); ++i)
        if (Object::cast_to<BrainPoseModifier3D>(skeleton->get_child(i)))
            return;
    BrainPoseModifier3D *modifier = memnew(BrainPoseModifier3D);
    modifier->set_name("BrainPoseModifier3D");
    // The modifier is the skeleton's child: its path to this node starts
    // one level up.
    modifier->set_character_path(
        NodePath(String("../") + String(skeleton->get_path_to(this))));
    skeleton->call_deferred("add_child", modifier);
}

// --- Channel adapter ------------------------------------------------------

uint32_t
BrainCharacter::_resolve(const Variant &which, const HashMap<StringName, uint32_t> &names,
                         size_t count) const
{
    switch (which.get_type()) {
    case Variant::INT: {
        const int64_t index = which;
        return index >= 0 && size_t(index) < count ? uint32_t(index) : BRAIN_NONE;
    }
    case Variant::STRING_NAME: {
        const uint32_t *index = names.getptr(StringName(which));
        return index ? *index : BRAIN_NONE;
    }
    case Variant::STRING: {
        const uint32_t *index = names.getptr(StringName(String(which)));
        return index ? *index : BRAIN_NONE;
    }
    default:
        return BRAIN_NONE;
    }
}

uint32_t
BrainCharacter::_channel(const Variant &channel) const
{
    return _core ? _resolve(channel, _channelNames, _core->GetProgram().GetChannels().size())
                 : BRAIN_NONE;
}

uint32_t
BrainCharacter::_source(const Variant &source) const
{
    if (source.get_type() == Variant::NIL)
        return 0;
    return _core ? _resolve(source, _sourceNames, _core->GetProgram().GetSources().size())
                 : BRAIN_NONE;
}

int64_t
BrainCharacter::channel_index(const StringName &name) const
{
    const uint32_t *index = _channelNames.getptr(name);
    return index ? int64_t(*index) : -1;
}

int64_t
BrainCharacter::source_index(const StringName &name) const
{
    const uint32_t *index = _sourceNames.getptr(name);
    return index ? int64_t(*index) : -1;
}

bool
BrainCharacter::push_input(const Variant &channel, const Variant &value, const Variant &source)
{
    const uint32_t c = _channel(channel), s = _source(source);
    if (c == BRAIN_NONE || s == BRAIN_NONE)
        return false;
    brain_value v;
    if (!VariantToValue(value, _core->GetProgram().GetChannels()[c].type, &v))
        return false;
    return _core->PushInput(c, s, v);
}

bool
BrainCharacter::set_input(const Variant &channel, const Variant &value, const Variant &source)
{
    const uint32_t c = _channel(channel), s = _source(source);
    if (c == BRAIN_NONE || s == BRAIN_NONE)
        return false;
    brain_value v;
    if (!VariantToValue(value, _core->GetProgram().GetChannels()[c].type, &v))
        return false;
    return _core->SetHeldInput(c, s, v);
}

bool
BrainCharacter::clear_input(const Variant &channel, const Variant &source)
{
    const uint32_t c = _channel(channel), s = _source(source);
    return c != BRAIN_NONE && s != BRAIN_NONE && _core->ClearHeldInput(c, s);
}

bool
BrainCharacter::bind_action(const StringName &action, const Variant &channel, int64_t mode,
                            const Variant &source)
{
    if (!_core && _brainProgram.is_valid() && is_inside_tree())
        rebind();
    const uint32_t c = _channel(channel), s = _source(source);
    if (c == BRAIN_NONE || s == BRAIN_NONE) {
        UtilityFunctions::push_error("BrainCharacter.bind_action: unknown channel or source");
        return false;
    }
    if (!InputMap::get_singleton()->has_action(action)) {
        UtilityFunctions::push_error("BrainCharacter.bind_action: no InputMap action ", action);
        return false;
    }
    if (mode == BIND_AUTO) {
        switch (_core->GetProgram().GetChannels()[c].type) {
        case BRAIN_BOOL: mode = BIND_BUTTON; break;
        case BRAIN_EVENT: mode = BIND_PRESS; break;
        case BRAIN_FLOAT: mode = BIND_STRENGTH; break;
        default:
            UtilityFunctions::push_error("BrainCharacter.bind_action: channel type has no "
                                         "single-action mode; use bind_axis or bind_vector");
            return false;
        }
    }
    if (mode != BIND_BUTTON && mode != BIND_PRESS && mode != BIND_STRENGTH) {
        UtilityFunctions::push_error("BrainCharacter.bind_action: mode must be BIND_AUTO, "
                                     "BIND_BUTTON, BIND_PRESS or BIND_STRENGTH");
        return false;
    }
    InputBindings &bindings = _core->GetBindings();
    const uint32_t index = bindings.InternAction(ToStd(String(action)));
    if (index == _actions.size())
        _actions.push_back({action, index});
    std::string error;
    if (!bindings.Bind(_core->GetProgram(), c, s, usdbrain::BindMode(mode), &index, 1, 0,
                       &error)) {
        UtilityFunctions::push_error("BrainCharacter.bind_action: ", ToGodot(error));
        return false;
    }
    BindingSpec spec;
    spec.actions[0] = action;
    spec.channel = channel;
    spec.source = source;
    spec.mode = mode;
    _remember(spec);
    return true;
}

bool
BrainCharacter::bind_axis(const StringName &negative, const StringName &positive,
                          const Variant &channel, const Variant &source)
{
    if (!_core && _brainProgram.is_valid() && is_inside_tree())
        rebind();
    const uint32_t c = _channel(channel), s = _source(source);
    if (c == BRAIN_NONE || s == BRAIN_NONE) {
        UtilityFunctions::push_error("BrainCharacter.bind_axis: unknown channel or source");
        return false;
    }
    InputMap *map = InputMap::get_singleton();
    if (!map->has_action(negative) || !map->has_action(positive)) {
        UtilityFunctions::push_error("BrainCharacter.bind_axis: unknown InputMap action");
        return false;
    }
    InputBindings &bindings = _core->GetBindings();
    uint32_t indices[2];
    const StringName names[2] = {negative, positive};
    for (int k = 0; k < 2; ++k) {
        indices[k] = bindings.InternAction(ToStd(String(names[k])));
        if (indices[k] == _actions.size())
            _actions.push_back({names[k], indices[k]});
    }
    std::string error;
    if (!bindings.Bind(_core->GetProgram(), c, s, usdbrain::BindMode::Axis, indices, 2, 0,
                       &error)) {
        UtilityFunctions::push_error("BrainCharacter.bind_axis: ", ToGodot(error));
        return false;
    }
    BindingSpec spec;
    spec.actions[0] = negative;
    spec.actions[1] = positive;
    spec.channel = channel;
    spec.source = source;
    spec.mode = BIND_AXIS;
    _remember(spec);
    return true;
}

bool
BrainCharacter::bind_vector(const StringName &negative_x, const StringName &positive_x,
                            const StringName &negative_y, const StringName &positive_y,
                            const Variant &channel, double deadzone, const Variant &source)
{
    if (!_core && _brainProgram.is_valid() && is_inside_tree())
        rebind();
    const uint32_t c = _channel(channel), s = _source(source);
    if (c == BRAIN_NONE || s == BRAIN_NONE) {
        UtilityFunctions::push_error("BrainCharacter.bind_vector: unknown channel or source");
        return false;
    }
    InputMap *map = InputMap::get_singleton();
    const StringName names[4] = {negative_x, positive_x, negative_y, positive_y};
    for (const StringName &name : names)
        if (!map->has_action(name)) {
            UtilityFunctions::push_error("BrainCharacter.bind_vector: no InputMap action ",
                                         name);
            return false;
        }
    float zone = float(deadzone);
    if (deadzone < 0.0) {
        // Input.get_vector's default: the average of the four deadzones.
        zone = 0.25f * (map->action_get_deadzone(positive_x) +
                        map->action_get_deadzone(negative_x) +
                        map->action_get_deadzone(positive_y) +
                        map->action_get_deadzone(negative_y));
    }
    InputBindings &bindings = _core->GetBindings();
    uint32_t indices[4];
    for (int k = 0; k < 4; ++k) {
        indices[k] = bindings.InternAction(ToStd(String(names[k])));
        if (indices[k] == _actions.size())
            _actions.push_back({names[k], indices[k]});
    }
    std::string error;
    if (!bindings.Bind(_core->GetProgram(), c, s, usdbrain::BindMode::Vector, indices, 4, zone,
                       &error)) {
        UtilityFunctions::push_error("BrainCharacter.bind_vector: ", ToGodot(error));
        return false;
    }
    BindingSpec spec;
    for (int k = 0; k < 4; ++k)
        spec.actions[k] = names[k];
    spec.channel = channel;
    spec.source = source;
    spec.mode = BIND_VECTOR;
    spec.deadzone = deadzone;
    _remember(spec);
    return true;
}

int64_t
BrainCharacter::unbind_channel(const Variant &channel)
{
    const uint32_t c = _channel(channel);
    if (c == BRAIN_NONE)
        return 0;
    for (size_t i = _bindingSpecs.size(); i-- > 0;)
        if (_channel(_bindingSpecs[i].channel) == c)
            _bindingSpecs.erase(_bindingSpecs.begin() + long(i));
    return int64_t(_core->GetBindings().Unbind(c));
}

void
BrainCharacter::_sample_actions()
{
    if (_actions.empty())
        return;
    Input *input = Input::get_singleton();
    ActionSample *samples = _core->GetBindings().GetSamples();
    for (const ActionRef &a : _actions) {
        ActionSample &s = samples[a.index];
        s.strength = float(input->get_action_strength(a.name, false));
        s.rawStrength = float(input->get_action_raw_strength(a.name, false));
        s.pressed = input->is_action_pressed(a.name, false);
        s.justPressed = input->is_action_just_pressed(a.name, false);
    }
}

bool
BrainCharacter::set_source_enabled(const Variant &source, bool enabled)
{
    const uint32_t s = _source(source);
    return s != BRAIN_NONE && brain_set_source_enabled(_core->GetBrain(), s, enabled ? 1 : 0);
}

bool
BrainCharacter::is_source_enabled(const Variant &source) const
{
    const uint32_t s = _source(source);
    return s != BRAIN_NONE && brain_get_source_enabled(_core->GetBrain(), s);
}

int64_t
BrainCharacter::find_rig_input(const String &name) const
{
    const uint32_t *index = _rigInputNames.getptr(StringName(name));
    return index ? int64_t(*index) : -1;
}

bool
BrainCharacter::push_drag(const Variant &rig_input, const Variant &value, bool held)
{
    if (!_core)
        return false;
    const uint32_t input = _resolve(rig_input, _rigInputNames,
                                    _core->GetRig() ? _core->GetRig()->GetInputCount() : 0);
    if (input == BRAIN_NONE)
        return false;
    if (!held)
        return brain_push_drag(_core->GetBrain(), input, nullptr, 0) != 0;
    // The dragged value's brain type follows the Variant: float, bool, int,
    // Vector3 (float3) or Quaternion (quatf).
    uint8_t type = BRAIN_FLOAT;
    switch (value.get_type()) {
    case Variant::BOOL: type = BRAIN_BOOL; break;
    case Variant::INT: type = BRAIN_INT; break;
    case Variant::FLOAT: type = BRAIN_FLOAT; break;
    case Variant::VECTOR3: type = BRAIN_FLOAT3; break;
    case Variant::QUATERNION: type = BRAIN_QUATF; break;
    default: return false;
    }
    brain_value v;
    if (!VariantToValue(value, type, &v))
        return false;
    return brain_push_drag(_core->GetBrain(), input, &v, 1) != 0;
}

// --- Reading --------------------------------------------------------------

Variant
BrainCharacter::get_out_channel(const Variant &channel) const
{
    const uint32_t c = _channel(channel);
    brain_value v;
    if (c == BRAIN_NONE || !brain_get_out_channel(_core->GetBrain(), c, &v))
        return Variant();
    return ValueToVariant(v);
}

Variant
BrainCharacter::get_slot(const Variant &slot) const
{
    if (!_core)
        return Variant();
    const uint32_t s = _resolve(slot, _slotNames, _core->GetProgram().GetSlots().size());
    brain_value v;
    if (s == BRAIN_NONE || !brain_get_slot(_core->GetBrain(), s, &v))
        return Variant();
    return ValueToVariant(v);
}

String
BrainCharacter::get_active_state(const Variant &machine) const
{
    if (!_core)
        return String();
    const uint32_t m =
        _resolve(machine, _machineNames, _core->GetProgram().GetMachines().size());
    if (m == BRAIN_NONE)
        return String();
    const uint32_t state = brain_get_active_state(_core->GetBrain(), m);
    const auto &states = _core->GetProgram().GetStates();
    return state < states.size() ? ToGodot(states[state]) : String();
}

int64_t
BrainCharacter::get_tick_count() const
{
    return _core ? int64_t(_core->GetTickCount()) : 0;
}

int64_t
BrainCharacter::get_dropped_steps() const
{
    return _core ? int64_t(_core->GetClock().GetDroppedSteps()) : 0;
}

bool
BrainCharacter::is_failed() const
{
    return _core && _core->IsFailed();
}

String
BrainCharacter::get_last_error() const
{
    if (_core && _core->IsFailed())
        return ToGodot(_core->GetLastError());
    return _lastError;
}

// --- Tick driver ----------------------------------------------------------

int64_t
BrainCharacter::advance(double delta)
{
    if (!_core)
        return 0;
    _sample_actions();
    const uint32_t ran = _core->Advance(delta);
    if (_core->IsFailed())
        _report("the brain failed: " + ToGodot(_core->GetLastError()));
    return int64_t(ran);
}

bool
BrainCharacter::step()
{
    if (!_core)
        return false;
    const bool ran = _core->Step();
    if (!ran && _core->IsFailed())
        _report("the brain failed: " + ToGodot(_core->GetLastError()));
    return ran;
}

double
BrainCharacter::get_step_seconds() const
{
    return _core ? _core->GetClock().GetStepSeconds() : 0.0;
}

double
BrainCharacter::get_interpolation_alpha() const
{
    if (!_core)
        return 1.0;
    Engine *engine = Engine::get_singleton();
    double pending = _core->GetClock().GetPendingSeconds();
    if (_autoTick && !engine->is_in_physics_frame()) {
        const int32_t ticks = engine->get_physics_ticks_per_second();
        if (ticks > 0)
            pending += engine->get_physics_interpolation_fraction() / double(ticks);
    }
    const double alpha = pending / _core->GetClock().GetStepSeconds();
    return alpha < 0.0 ? 0.0 : (alpha > 1.0 ? 1.0 : alpha);
}

// --- Rollback -------------------------------------------------------------

PackedByteArray
BrainCharacter::snapshot() const
{
    PackedByteArray bytes;
    if (!_core)
        return bytes;
    std::vector<uint8_t> data;
    if (_core->Snapshot(&data) == 0)
        return bytes;
    bytes.resize(int64_t(data.size()));
    std::memcpy(bytes.ptrw(), data.data(), data.size());
    return bytes;
}

bool
BrainCharacter::restore(const PackedByteArray &bytes)
{
    if (!_core)
        return false;
    _capsulePending = false;
    return _core->Restore(bytes.ptr(), size_t(bytes.size()));
}

PackedInt32Array
BrainCharacter::get_last_restore_resets() const
{
    PackedInt32Array resets;
    if (_core)
        for (uint32_t input : _core->GetLastRestoreResets())
            resets.push_back(int32_t(input));
    return resets;
}

// --- Pose bridge support --------------------------------------------------

PackedStringArray
BrainCharacter::get_joint_paths() const
{
    PackedStringArray paths;
    if (_core && _core->GetRig())
        for (size_t j = 0; j < _core->GetRig()->GetJointCount(); ++j)
            paths.push_back(ToGodot(_core->GetRig()->GetJointPath(j)));
    return paths;
}

int64_t
BrainCharacter::get_joint_count() const
{
    return _core ? int64_t(_core->GetJointCount()) : 0;
}

Transform3D
BrainCharacter::get_joint_transform(int64_t joint, bool interpolated) const
{
    if (!_core || joint < 0 || size_t(joint) >= _core->GetJointCount())
        return Transform3D();
    if (!interpolated)
        return ToTransform3D(_core->GetCurrentPose()[joint]);
    return ToTransform3D(_core->InterpolateJoint(size_t(joint), float(get_interpolation_alpha())));
}

// --- Debug ----------------------------------------------------------------

Dictionary
BrainCharacter::get_debug_active_states() const
{
    Dictionary d;
    if (!_core)
        return d;
    const auto &machines = _core->GetProgram().GetMachines();
    for (size_t m = 0; m < machines.size(); ++m)
        d[ToGodot(machines[m])] = get_active_state(int64_t(m));
    return d;
}

Dictionary
BrainCharacter::get_debug_slots() const
{
    Dictionary d;
    if (!_core)
        return d;
    const auto &slots = _core->GetProgram().GetSlots();
    for (size_t s = 0; s < slots.size(); ++s) {
        brain_value v;
        if (brain_get_slot(_core->GetBrain(), uint32_t(s), &v))
            d[ToGodot(slots[s].label)] = ValueToVariant(v);
    }
    return d;
}

// --- Engine hooks ---------------------------------------------------------

CharacterBody3D *
BrainCharacter::_body() const
{
    if (_bodyPath.is_empty())
        return nullptr;
    return Object::cast_to<CharacterBody3D>(get_node_or_null(_bodyPath));
}

void
BrainCharacter::_before_tick(CharacterCore &core)
{
    if (_positionChannel == BRAIN_NONE && _velocityChannel == BRAIN_NONE)
        return;
    CharacterBody3D *body = _body();
    if (!body)
        return;
    const uint32_t source = _rootSource >= 0 ? uint32_t(_rootSource) : 0;
    if (_positionChannel != BRAIN_NONE) {
        const Vector3 p = body->get_global_position();
        const brain_value v = MakeFloat3(float(p.x), float(p.y), float(p.z));
        core.PushInput(_positionChannel, source, v);
    }
    if (_velocityChannel != BRAIN_NONE) {
        const Vector3 p = body->get_velocity();
        const brain_value v = MakeFloat3(float(p.x), float(p.y), float(p.z));
        core.PushInput(_velocityChannel, source, v);
    }
}

void
BrainCharacter::_move_capsule(const float velocity[3], float dt)
{
    // Called inside brain_tick: only record; the body moves after the tick.
    _capsulePending = true;
    for (int k = 0; k < 3; ++k)
        _capsuleVelocity[k] = velocity[k];
    _capsuleDt = dt;
}

void
BrainCharacter::_after_step(CharacterCore &core)
{
    if (_capsulePending) {
        _capsulePending = false;
        if (CharacterBody3D *body = _body()) {
            // Character space is this node's frame: rotate into world space.
            const Basis basis = get_global_transform().basis.orthonormalized();
            Vector3 v = basis.xform(
                Vector3(_capsuleVelocity[0], _capsuleVelocity[1], _capsuleVelocity[2]));
            if (_applyGravity && _capsuleVelocity[1] == 0.0f) {
                const double g = double(ProjectSettings::get_singleton()->get_setting(
                    "physics/3d/default_gravity", 9.8));
                v.y = body->is_on_floor() ? 0.0f
                                          : float(body->get_velocity().y - g * _capsuleDt);
            }
            // move_and_slide moves by velocity * the physics delta; scale so
            // it moves by velocity * the brain's step, then read back the
            // resolved velocity in true units.
            double physicsDelta = get_physics_process_delta_time();
            if (!(physicsDelta > 0.0))
                physicsDelta = _capsuleDt;
            const double scale = double(_capsuleDt) / physicsDelta;
            body->set_velocity(v * real_t(scale));
            body->move_and_slide();
            if (scale > 0.0)
                body->set_velocity(body->get_velocity() / real_t(scale));
        }
    }
    emit_signal("stepped", int64_t(core.GetTickCount()));
}

void
BrainCharacter::_on_event(uint32_t output, uint8_t phase, const brain_value *payload,
                          size_t count)
{
    if (output >= _outputNames.size())
        return;
    Array values;
    for (size_t k = 0; k < count; ++k)
        values.push_back(ValueToVariant(payload[k]));
    emit_signal("brain_event", _outputNames[output], int64_t(phase), values);
    if (_eventSignals && _eventSignalNames[output] != StringName())
        emit_signal(_eventSignalNames[output], int64_t(phase), values);
}

bool
BrainCharacter::_query_sensor(uint32_t sensor, brain_value *result, float *confidence)
{
    // Inside brain_tick: read the world, never the brain.
    const auto &sensors = _core->GetProgram().GetSensors();
    if (sensor >= sensors.size() || sensor >= _sensors.size())
        return false;
    const ProgramInfo::Sensor &info = sensors[sensor];
    const SensorBind &bind = _sensors[sensor];
    const Transform3D self = get_global_transform();

    // The origin: the sensor's rig input as the brain last wrote it (a
    // point in the rig's asset space, i.e. this node's local space), else
    // this node's origin.
    Vector3 origin = self.origin;
    uint8_t kind = 0;
    const void *data = nullptr;
    if (info.originInput != BRAIN_NONE &&
        _core->GetRigInputValue(info.originInput, &kind, &data)) {
        double p[3] = {0, 0, 0};
        bool have = true;
        if (kind == 6) {
            const double *d = static_cast<const double *>(data);
            p[0] = d[0];
            p[1] = d[1];
            p[2] = d[2];
        } else if (kind == 7) {
            const float *f = static_cast<const float *>(data);
            p[0] = f[0];
            p[1] = f[1];
            p[2] = f[2];
        } else if (kind == 4) {
            const double *m = static_cast<const double *>(data);
            p[0] = m[12];
            p[1] = m[13];
            p[2] = m[14];
        } else {
            have = false;
        }
        if (have) {
            float local[3];
            PointFromRig(p, _core->GetRigSpace(), local);
            origin = self.xform(Vector3(local[0], local[1], local[2]));
        }
    }

    if (_sensorHandler.is_valid()) {
        Dictionary query;
        query["sensor"] = int64_t(sensor);
        query["label"] = ToGodot(info.label);
        query["kind"] = int64_t(info.kind);
        query["range"] = double(info.range);
        query["fov"] = double(info.fov);
        query["origin"] = origin;
        query["result_type"] = int64_t(info.resultType);
        const Variant answer = _sensorHandler.call(query);
        if (answer.get_type() == Variant::NIL)
            return false;
        return VariantToValue(answer, info.resultType, result);
    }

    Ref<World3D> world = get_world_3d();
    if (world.is_null())
        return false;
    PhysicsDirectSpaceState3D *space = world->get_direct_space_state();
    if (!space)
        return false;
    const Vector3 forward = -self.basis.get_column(2).normalized();
    const float range = info.range > 0 ? info.range : 0.0f;
    TypedArray<RID> exclude;
    if (CharacterBody3D *body = _body())
        exclude.push_back(body->get_rid());

    const auto groupOk = [&](Object *collider) {
        if (bind.groups.empty())
            return true;
        Node *node = Object::cast_to<Node>(collider);
        if (!node)
            return false;
        for (const StringName &g : bind.groups)
            if (node->is_in_group(g))
                return true;
        return false;
    };
    const auto toLocal = [&](const Vector3 &world) { return self.affine_inverse().xform(world); };

    // Answers by result type: Bool "found", Int a count, Float a distance
    // (range when nothing was found), Float3 a point in this node's space.
    const auto answer = [&](bool found, int64_t count, float distance, const Vector3 &point) {
        switch (info.resultType) {
        case BRAIN_BOOL: *result = MakeBool(found); return true;
        case BRAIN_INT: *result = MakeInt(int32_t(count)); return true;
        case BRAIN_FLOAT: *result = MakeFloat(found ? distance : range); return true;
        case BRAIN_FLOAT3: {
            if (!found)
                return false;
            const Vector3 p = toLocal(point);
            *result = MakeFloat3(float(p.x), float(p.y), float(p.z));
            return true;
        }
        default: return false;
        }
    };
    *confidence = 1.0f;

    if (info.kind == BrainProgram::SENSOR_RAYCAST) {
        _rayQuery->set_from(origin);
        _rayQuery->set_to(origin + forward * range);
        _rayQuery->set_collision_mask(uint32_t(bind.mask));
        _rayQuery->set_exclude(exclude);
        const Dictionary hit = space->intersect_ray(_rayQuery);
        const bool found = !hit.is_empty() && groupOk(static_cast<Object *>(hit["collider"]));
        const Vector3 point = found ? Vector3(hit["position"]) : origin;
        return answer(found, found ? 1 : 0, float(origin.distance_to(point)), point);
    }

    // Sight, hearing, proximity and nav queries start from the colliders
    // in range.
    _sphere->set_radius(range > 0 ? range : 0.001f);
    _shapeQuery->set_transform(Transform3D(Basis(), origin));
    _shapeQuery->set_collision_mask(uint32_t(bind.mask));
    _shapeQuery->set_exclude(exclude);
    const TypedArray<Dictionary> hits = space->intersect_shape(_shapeQuery, 32);
    int64_t count = 0;
    float nearest = range;
    Vector3 nearestPoint = origin;
    bool found = false;
    const float cosHalf = float(std::cos(double(info.fov) * 0.5 * 3.14159265358979323846 / 180.0));
    for (int64_t i = 0; i < hits.size(); ++i) {
        const Dictionary hit = hits[i];
        Object *collider = static_cast<Object *>(hit["collider"]);
        if (!groupOk(collider))
            continue;
        Node3D *node = Object::cast_to<Node3D>(collider);
        if (!node)
            continue;
        const Vector3 at = node->get_global_position();
        const Vector3 to = at - origin;
        const float distance = float(to.length());
        if (info.kind == BrainProgram::SENSOR_SIGHT) {
            if (info.fov < 360.0f && distance > 0.0f &&
                float(forward.dot(to / distance)) < cosHalf)
                continue;
            // Line of sight: the first thing the ray hits is the target.
            _rayQuery->set_from(origin);
            _rayQuery->set_to(at);
            _rayQuery->set_collision_mask(uint32_t(bind.mask));
            _rayQuery->set_exclude(exclude);
            const Dictionary los = space->intersect_ray(_rayQuery);
            if (!los.is_empty() && static_cast<Object *>(los["collider"]) != collider)
                continue;
        }
        ++count;
        if (!found || distance < nearest) {
            nearest = distance;
            nearestPoint = at;
            found = true;
        }
    }
    if (info.kind == BrainProgram::SENSOR_NAV_QUERY) {
        if (!found)
            return answer(false, 0, range, origin);
        const RID map = world->get_navigation_map();
        const PackedVector3Array path =
            NavigationServer3D::get_singleton()->map_get_path(map, origin, nearestPoint, true);
        if (path.is_empty())
            return answer(false, 0, range, origin);
        float length = 0;
        for (int64_t i = 1; i < path.size(); ++i)
            length += float(path[i - 1].distance_to(path[i]));
        const Vector3 next = path.size() > 1 ? path[1] : path[0];
        return answer(true, path.size(), length, next);
    }
    return answer(found, count, nearest, nearestPoint);
}

// --- Registration ---------------------------------------------------------

void
BrainCharacter::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_brain_program", "program"),
                         &BrainCharacter::set_brain_program);
    ClassDB::bind_method(D_METHOD("get_brain_program"), &BrainCharacter::get_brain_program);
    ClassDB::bind_method(D_METHOD("set_rig_program", "rig"), &BrainCharacter::set_rig_program);
    ClassDB::bind_method(D_METHOD("get_rig_program"), &BrainCharacter::get_rig_program);
    ClassDB::bind_method(D_METHOD("set_seed", "seed"), &BrainCharacter::set_seed);
    ClassDB::bind_method(D_METHOD("get_seed"), &BrainCharacter::get_seed);
    ClassDB::bind_method(D_METHOD("set_skeleton_path", "path"),
                         &BrainCharacter::set_skeleton_path);
    ClassDB::bind_method(D_METHOD("get_skeleton_path"), &BrainCharacter::get_skeleton_path);
    ClassDB::bind_method(D_METHOD("set_body_path", "path"), &BrainCharacter::set_body_path);
    ClassDB::bind_method(D_METHOD("get_body_path"), &BrainCharacter::get_body_path);
    ClassDB::bind_method(D_METHOD("set_auto_tick", "enabled"), &BrainCharacter::set_auto_tick);
    ClassDB::bind_method(D_METHOD("get_auto_tick"), &BrainCharacter::get_auto_tick);
    ClassDB::bind_method(D_METHOD("set_max_steps_per_frame", "steps"),
                         &BrainCharacter::set_max_steps_per_frame);
    ClassDB::bind_method(D_METHOD("get_max_steps_per_frame"),
                         &BrainCharacter::get_max_steps_per_frame);
    ClassDB::bind_method(D_METHOD("set_rig_up_axis", "axis"), &BrainCharacter::set_rig_up_axis);
    ClassDB::bind_method(D_METHOD("get_rig_up_axis"), &BrainCharacter::get_rig_up_axis);
    ClassDB::bind_method(D_METHOD("set_rig_meters_per_unit", "meters"),
                         &BrainCharacter::set_rig_meters_per_unit);
    ClassDB::bind_method(D_METHOD("get_rig_meters_per_unit"),
                         &BrainCharacter::get_rig_meters_per_unit);
    ClassDB::bind_method(D_METHOD("set_position_channel", "name"),
                         &BrainCharacter::set_position_channel);
    ClassDB::bind_method(D_METHOD("get_position_channel"), &BrainCharacter::get_position_channel);
    ClassDB::bind_method(D_METHOD("set_velocity_channel", "name"),
                         &BrainCharacter::set_velocity_channel);
    ClassDB::bind_method(D_METHOD("get_velocity_channel"), &BrainCharacter::get_velocity_channel);
    ClassDB::bind_method(D_METHOD("set_root_motion_source", "source"),
                         &BrainCharacter::set_root_motion_source);
    ClassDB::bind_method(D_METHOD("get_root_motion_source"),
                         &BrainCharacter::get_root_motion_source);
    ClassDB::bind_method(D_METHOD("set_apply_gravity", "enabled"),
                         &BrainCharacter::set_apply_gravity);
    ClassDB::bind_method(D_METHOD("get_apply_gravity"), &BrainCharacter::get_apply_gravity);
    ClassDB::bind_method(D_METHOD("set_sensor_tag_layers", "layers"),
                         &BrainCharacter::set_sensor_tag_layers);
    ClassDB::bind_method(D_METHOD("get_sensor_tag_layers"),
                         &BrainCharacter::get_sensor_tag_layers);
    ClassDB::bind_method(D_METHOD("set_sensor_tag_groups", "groups"),
                         &BrainCharacter::set_sensor_tag_groups);
    ClassDB::bind_method(D_METHOD("get_sensor_tag_groups"),
                         &BrainCharacter::get_sensor_tag_groups);
    ClassDB::bind_method(D_METHOD("set_sensor_default_mask", "mask"),
                         &BrainCharacter::set_sensor_default_mask);
    ClassDB::bind_method(D_METHOD("get_sensor_default_mask"),
                         &BrainCharacter::get_sensor_default_mask);
    ClassDB::bind_method(D_METHOD("set_sensor_handler", "handler"),
                         &BrainCharacter::set_sensor_handler);
    ClassDB::bind_method(D_METHOD("get_sensor_handler"), &BrainCharacter::get_sensor_handler);
    ClassDB::bind_method(D_METHOD("set_emit_event_signals", "enabled"),
                         &BrainCharacter::set_emit_event_signals);
    ClassDB::bind_method(D_METHOD("get_emit_event_signals"),
                         &BrainCharacter::get_emit_event_signals);

    ClassDB::bind_method(D_METHOD("rebind"), &BrainCharacter::rebind);
    ClassDB::bind_method(D_METHOD("unbind"), &BrainCharacter::unbind);
    ClassDB::bind_method(D_METHOD("is_bound"), &BrainCharacter::is_bound);
    ClassDB::bind_method(D_METHOD("channel_index", "name"), &BrainCharacter::channel_index);
    ClassDB::bind_method(D_METHOD("source_index", "name"), &BrainCharacter::source_index);
    ClassDB::bind_method(D_METHOD("push_input", "channel", "value", "source"),
                         &BrainCharacter::push_input, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("set_input", "channel", "value", "source"),
                         &BrainCharacter::set_input, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("clear_input", "channel", "source"),
                         &BrainCharacter::clear_input, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("bind_action", "action", "channel", "mode", "source"),
                         &BrainCharacter::bind_action, DEFVAL(BIND_AUTO), DEFVAL(0));
    ClassDB::bind_method(D_METHOD("bind_axis", "negative", "positive", "channel", "source"),
                         &BrainCharacter::bind_axis, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("bind_vector", "negative_x", "positive_x", "negative_y",
                                  "positive_y", "channel", "deadzone", "source"),
                         &BrainCharacter::bind_vector, DEFVAL(-1.0), DEFVAL(0));
    ClassDB::bind_method(D_METHOD("unbind_channel", "channel"), &BrainCharacter::unbind_channel);
    ClassDB::bind_method(D_METHOD("set_source_enabled", "source", "enabled"),
                         &BrainCharacter::set_source_enabled);
    ClassDB::bind_method(D_METHOD("is_source_enabled", "source"),
                         &BrainCharacter::is_source_enabled);
    ClassDB::bind_method(D_METHOD("push_drag", "rig_input", "value", "held"),
                         &BrainCharacter::push_drag, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("find_rig_input", "name"), &BrainCharacter::find_rig_input);
    ClassDB::bind_method(D_METHOD("get_out_channel", "channel"),
                         &BrainCharacter::get_out_channel);
    ClassDB::bind_method(D_METHOD("get_slot", "slot"), &BrainCharacter::get_slot);
    ClassDB::bind_method(D_METHOD("get_active_state", "machine"),
                         &BrainCharacter::get_active_state);
    ClassDB::bind_method(D_METHOD("get_tick_count"), &BrainCharacter::get_tick_count);
    ClassDB::bind_method(D_METHOD("get_dropped_steps"), &BrainCharacter::get_dropped_steps);
    ClassDB::bind_method(D_METHOD("is_failed"), &BrainCharacter::is_failed);
    ClassDB::bind_method(D_METHOD("get_last_error"), &BrainCharacter::get_last_error);
    ClassDB::bind_method(D_METHOD("advance", "delta"), &BrainCharacter::advance);
    ClassDB::bind_method(D_METHOD("step"), &BrainCharacter::step);
    ClassDB::bind_method(D_METHOD("get_interpolation_alpha"),
                         &BrainCharacter::get_interpolation_alpha);
    ClassDB::bind_method(D_METHOD("get_step_seconds"), &BrainCharacter::get_step_seconds);
    ClassDB::bind_method(D_METHOD("snapshot"), &BrainCharacter::snapshot);
    ClassDB::bind_method(D_METHOD("restore", "bytes"), &BrainCharacter::restore);
    ClassDB::bind_method(D_METHOD("get_last_restore_resets"),
                         &BrainCharacter::get_last_restore_resets);
    ClassDB::bind_method(D_METHOD("get_joint_paths"), &BrainCharacter::get_joint_paths);
    ClassDB::bind_method(D_METHOD("get_joint_count"), &BrainCharacter::get_joint_count);
    ClassDB::bind_method(D_METHOD("get_joint_transform", "joint", "interpolated"),
                         &BrainCharacter::get_joint_transform, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("get_debug_active_states"),
                         &BrainCharacter::get_debug_active_states);
    ClassDB::bind_method(D_METHOD("get_debug_slots"), &BrainCharacter::get_debug_slots);

    ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "brain_program", PROPERTY_HINT_RESOURCE_TYPE,
                              "BrainProgram"),
                 "set_brain_program", "get_brain_program");
    ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rig_program", PROPERTY_HINT_RESOURCE_TYPE,
                              "RigProgram"),
                 "set_rig_program", "get_rig_program");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "skeleton_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES,
                              "Skeleton3D"),
                 "set_skeleton_path", "get_skeleton_path");
    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "body_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES,
                              "CharacterBody3D"),
                 "set_body_path", "get_body_path");
    ADD_GROUP("Tick", "");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_tick"), "set_auto_tick", "get_auto_tick");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "max_steps_per_frame", PROPERTY_HINT_RANGE, "0,64"),
                 "set_max_steps_per_frame", "get_max_steps_per_frame");
    ADD_GROUP("Rig Space", "rig_");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "rig_up_axis", PROPERTY_HINT_ENUM, "Y,Z"),
                 "set_rig_up_axis", "get_rig_up_axis");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rig_meters_per_unit", PROPERTY_HINT_RANGE,
                              "0.0001,1000,0.0001,or_greater"),
                 "set_rig_meters_per_unit", "get_rig_meters_per_unit");
    ADD_GROUP("Root Motion", "");
    ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "position_channel"),
                 "set_position_channel", "get_position_channel");
    ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "velocity_channel"),
                 "set_velocity_channel", "get_velocity_channel");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "root_motion_source"), "set_root_motion_source",
                 "get_root_motion_source");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "apply_gravity"), "set_apply_gravity",
                 "get_apply_gravity");
    ADD_GROUP("Sensors", "sensor_");
    ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "sensor_tag_layers"),
                 "set_sensor_tag_layers", "get_sensor_tag_layers");
    ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "sensor_tag_groups"),
                 "set_sensor_tag_groups", "get_sensor_tag_groups");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "sensor_default_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS),
                 "set_sensor_default_mask", "get_sensor_default_mask");
    ADD_PROPERTY(PropertyInfo(Variant::CALLABLE, "sensor_handler", PROPERTY_HINT_NONE, "",
                              PROPERTY_USAGE_NONE),
                 "set_sensor_handler", "get_sensor_handler");
    ADD_GROUP("Events", "");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "emit_event_signals"), "set_emit_event_signals",
                 "get_emit_event_signals");
    ADD_GROUP("Debug", "debug_");
    ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "debug_active_states", PROPERTY_HINT_NONE, "",
                              PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_READ_ONLY),
                 "", "get_debug_active_states");
    ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "debug_slots", PROPERTY_HINT_NONE, "",
                              PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_READ_ONLY),
                 "", "get_debug_slots");

    ADD_SIGNAL(MethodInfo("brain_event", PropertyInfo(Variant::STRING_NAME, "output_name"),
                          PropertyInfo(Variant::INT, "phase"),
                          PropertyInfo(Variant::ARRAY, "payload")));
    ADD_SIGNAL(MethodInfo("stepped", PropertyInfo(Variant::INT, "tick")));
    ADD_SIGNAL(MethodInfo("brain_failed", PropertyInfo(Variant::STRING, "message")));

    BIND_ENUM_CONSTANT(BIND_AUTO);
    BIND_ENUM_CONSTANT(BIND_BUTTON);
    BIND_ENUM_CONSTANT(BIND_PRESS);
    BIND_ENUM_CONSTANT(BIND_STRENGTH);
    BIND_ENUM_CONSTANT(BIND_AXIS);
    BIND_ENUM_CONSTANT(BIND_VECTOR);
    BIND_ENUM_CONSTANT(UP_Y);
    BIND_ENUM_CONSTANT(UP_Z);
}

} // namespace godot
