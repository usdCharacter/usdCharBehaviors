#include "godot/brain_program.h"

#include "godot/rig_program.h"
#include "godot/variant_convert.h"

#include <godot_cpp/core/class_db.hpp>

using namespace usdbrain;

namespace godot {

namespace {

template <class T, class Get>
PackedStringArray
Names(const std::vector<T> &items, Get get)
{
    PackedStringArray names;
    names.resize(int64_t(items.size()));
    for (size_t i = 0; i < items.size(); ++i)
        names.set(int64_t(i), ToGodot(get(items[i])));
    return names;
}

const std::string &
Self(const std::string &s)
{
    return s;
}

} // namespace

Ref<BrainProgram>
BrainProgram::from_bytes(const PackedByteArray &bytes)
{
    Ref<BrainProgram> program;
    program.instantiate();
    program->set_data(bytes);
    return program;
}

void
BrainProgram::set_data(const PackedByteArray &bytes)
{
    _data = bytes;
    _info.reset();
    _error = String();
    if (bytes.is_empty()) {
        emit_changed();
        return;
    }
    std::string error;
    _info = ProgramInfo::Load(bytes.ptr(), size_t(bytes.size()), &error);
    if (!_info)
        _error = ToGodot(error);
    emit_changed();
}

double
BrainProgram::get_tick_rate() const
{
    return _info ? _info->GetTickRate() : 0.0;
}

int64_t
BrainProgram::get_seed() const
{
    return _info ? int64_t(_info->GetSeed()) : 0;
}

int64_t
BrainProgram::get_rig_hash() const
{
    return _info ? int64_t(_info->GetRigHash()) : 0;
}

int64_t
BrainProgram::get_rigexec_format() const
{
    return _info ? int64_t(_info->GetRigexecFormat()) : 0;
}

int64_t
BrainProgram::get_registry_abi() const
{
    return _info ? int64_t(_info->GetRegistryAbi()) : 0;
}

PackedStringArray
BrainProgram::get_channel_names() const
{
    if (!_info)
        return PackedStringArray();
    return Names(_info->GetChannels(),
                 [](const ProgramInfo::Channel &c) -> const std::string & { return c.label; });
}

int64_t
BrainProgram::find_channel(const String &label) const
{
    return _info ? IndexToInt(_info->FindChannel(ToStd(label))) : -1;
}

int64_t
BrainProgram::get_channel_type(int64_t channel) const
{
    if (!_info || channel < 0 || size_t(channel) >= _info->GetChannels().size())
        return -1;
    return _info->GetChannels()[size_t(channel)].type;
}

bool
BrainProgram::is_channel_out(int64_t channel) const
{
    if (!_info || channel < 0 || size_t(channel) >= _info->GetChannels().size())
        return false;
    return _info->GetChannels()[size_t(channel)].out;
}

PackedStringArray
BrainProgram::get_source_names() const
{
    return _info ? Names(_info->GetSources(), Self) : PackedStringArray();
}

int64_t
BrainProgram::find_source(const String &label) const
{
    return _info ? IndexToInt(_info->FindSource(ToStd(label))) : -1;
}

PackedStringArray
BrainProgram::get_tap_names() const
{
    if (!_info)
        return PackedStringArray();
    return Names(_info->GetTaps(),
                 [](const ProgramInfo::Tap &t) -> const std::string & { return t.label; });
}

Dictionary
BrainProgram::get_tap_info(int64_t tap) const
{
    Dictionary d;
    if (!_info || tap < 0 || size_t(tap) >= _info->GetTaps().size())
        return d;
    const ProgramInfo::Tap &t = _info->GetTaps()[size_t(tap)];
    d["label"] = ToGodot(t.label);
    d["rig_output"] = IndexToInt(t.rigOutput);
    d["slot"] = IndexToInt(t.slot);
    d["type"] = int64_t(t.type);
    return d;
}

PackedStringArray
BrainProgram::get_output_names() const
{
    if (!_info)
        return PackedStringArray();
    return Names(_info->GetOutputs(),
                 [](const ProgramInfo::Output &o) -> const std::string & { return o.label; });
}

int64_t
BrainProgram::find_output(const String &label) const
{
    return _info ? IndexToInt(_info->FindOutput(ToStd(label))) : -1;
}

int64_t
BrainProgram::get_output_kind(int64_t output) const
{
    if (!_info || output < 0 || size_t(output) >= _info->GetOutputs().size())
        return -1;
    return _info->GetOutputs()[size_t(output)].kind;
}

PackedStringArray
BrainProgram::get_event_names() const
{
    PackedStringArray names;
    if (!_info)
        return names;
    for (uint32_t output : _info->GetEventOutputs())
        names.push_back(ToGodot(_info->GetOutputs()[output].label));
    return names;
}

PackedStringArray
BrainProgram::get_sensor_names() const
{
    if (!_info)
        return PackedStringArray();
    return Names(_info->GetSensors(),
                 [](const ProgramInfo::Sensor &s) -> const std::string & { return s.label; });
}

Dictionary
BrainProgram::get_sensor_info(int64_t sensor) const
{
    Dictionary d;
    if (!_info || sensor < 0 || size_t(sensor) >= _info->GetSensors().size())
        return d;
    const ProgramInfo::Sensor &s = _info->GetSensors()[size_t(sensor)];
    d["label"] = ToGodot(s.label);
    d["kind"] = int64_t(s.kind);
    d["range"] = double(s.range);
    d["fov"] = double(s.fov);
    d["origin_input"] = IndexToInt(s.originInput);
    d["result_type"] = int64_t(s.resultType);
    d["period_ticks"] = int64_t(s.periodTicks);
    d["filter_tags"] = Names(s.filterTags, Self);
    return d;
}

PackedStringArray
BrainProgram::get_slot_names() const
{
    if (!_info)
        return PackedStringArray();
    return Names(_info->GetSlots(),
                 [](const ProgramInfo::Slot &s) -> const std::string & { return s.label; });
}

int64_t
BrainProgram::find_slot(const String &label) const
{
    return _info ? IndexToInt(_info->FindSlot(ToStd(label))) : -1;
}

int64_t
BrainProgram::get_slot_type(int64_t slot) const
{
    if (!_info || slot < 0 || size_t(slot) >= _info->GetSlots().size())
        return -1;
    return _info->GetSlots()[size_t(slot)].type;
}

PackedStringArray
BrainProgram::get_machine_names() const
{
    return _info ? Names(_info->GetMachines(), Self) : PackedStringArray();
}

PackedStringArray
BrainProgram::get_state_names() const
{
    return _info ? Names(_info->GetStates(), Self) : PackedStringArray();
}

Dictionary
BrainProgram::describe() const
{
    Dictionary d;
    d["valid"] = is_valid();
    d["error"] = _error;
    if (!_info)
        return d;
    d["tick_rate"] = get_tick_rate();
    d["seed"] = get_seed();
    d["rig_hash"] = get_rig_hash();
    d["rigexec_format"] = get_rigexec_format();
    d["registry_abi"] = get_registry_abi();
    d["rig_path"] = _rigPath;
    d["channels"] = get_channel_names();
    d["sources"] = get_source_names();
    d["taps"] = get_tap_names();
    d["outputs"] = get_output_names();
    d["events"] = get_event_names();
    d["sensors"] = get_sensor_names();
    d["slots"] = get_slot_names();
    d["machines"] = get_machine_names();
    d["states"] = get_state_names();
    return d;
}

String
BrainProgram::check_rig(const Ref<RigProgram> &rig) const
{
    if (!_info)
        return _error.is_empty() ? String("the BrainProgram holds no program") : _error;
    std::string error;
    if (rig.is_null()) {
        if (_info->CheckRig(0, 0, 0, &error))
            return String();
        return ToGodot(error) +
               " (set the paired .rigexec: the rig_program import option or "
               "BrainCharacter.rig_program)";
    }
    if (!rig->is_valid())
        return String("the rig was refused: ") + rig->get_load_error();
    if (!rig->get_tables()->CheckProgram(*_info, &error))
        return ToGodot(error);
    return String();
}

void
BrainProgram::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("check_rig", "rig"), &BrainProgram::check_rig);
    ClassDB::bind_static_method("BrainProgram", D_METHOD("from_bytes", "bytes"),
                                &BrainProgram::from_bytes);
    ClassDB::bind_method(D_METHOD("set_data", "bytes"), &BrainProgram::set_data);
    ClassDB::bind_method(D_METHOD("get_data"), &BrainProgram::get_data);
    ClassDB::bind_method(D_METHOD("set_rig_path", "path"), &BrainProgram::set_rig_path);
    ClassDB::bind_method(D_METHOD("get_rig_path"), &BrainProgram::get_rig_path);
    ClassDB::bind_method(D_METHOD("is_valid"), &BrainProgram::is_valid);
    ClassDB::bind_method(D_METHOD("get_load_error"), &BrainProgram::get_load_error);
    ClassDB::bind_method(D_METHOD("get_tick_rate"), &BrainProgram::get_tick_rate);
    ClassDB::bind_method(D_METHOD("get_seed"), &BrainProgram::get_seed);
    ClassDB::bind_method(D_METHOD("get_rig_hash"), &BrainProgram::get_rig_hash);
    ClassDB::bind_method(D_METHOD("get_rigexec_format"), &BrainProgram::get_rigexec_format);
    ClassDB::bind_method(D_METHOD("get_registry_abi"), &BrainProgram::get_registry_abi);
    ClassDB::bind_method(D_METHOD("get_channel_names"), &BrainProgram::get_channel_names);
    ClassDB::bind_method(D_METHOD("find_channel", "label"), &BrainProgram::find_channel);
    ClassDB::bind_method(D_METHOD("get_channel_type", "channel"),
                         &BrainProgram::get_channel_type);
    ClassDB::bind_method(D_METHOD("is_channel_out", "channel"), &BrainProgram::is_channel_out);
    ClassDB::bind_method(D_METHOD("get_source_names"), &BrainProgram::get_source_names);
    ClassDB::bind_method(D_METHOD("find_source", "label"), &BrainProgram::find_source);
    ClassDB::bind_method(D_METHOD("get_tap_names"), &BrainProgram::get_tap_names);
    ClassDB::bind_method(D_METHOD("get_tap_info", "tap"), &BrainProgram::get_tap_info);
    ClassDB::bind_method(D_METHOD("get_output_names"), &BrainProgram::get_output_names);
    ClassDB::bind_method(D_METHOD("find_output", "label"), &BrainProgram::find_output);
    ClassDB::bind_method(D_METHOD("get_output_kind", "output"), &BrainProgram::get_output_kind);
    ClassDB::bind_method(D_METHOD("get_event_names"), &BrainProgram::get_event_names);
    ClassDB::bind_method(D_METHOD("get_sensor_names"), &BrainProgram::get_sensor_names);
    ClassDB::bind_method(D_METHOD("get_sensor_info", "sensor"), &BrainProgram::get_sensor_info);
    ClassDB::bind_method(D_METHOD("get_slot_names"), &BrainProgram::get_slot_names);
    ClassDB::bind_method(D_METHOD("find_slot", "label"), &BrainProgram::find_slot);
    ClassDB::bind_method(D_METHOD("get_slot_type", "slot"), &BrainProgram::get_slot_type);
    ClassDB::bind_method(D_METHOD("get_machine_names"), &BrainProgram::get_machine_names);
    ClassDB::bind_method(D_METHOD("get_state_names"), &BrainProgram::get_state_names);
    ClassDB::bind_method(D_METHOD("describe"), &BrainProgram::describe);

    ADD_PROPERTY(PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data", PROPERTY_HINT_NONE, "",
                              PROPERTY_USAGE_STORAGE),
                 "set_data", "get_data");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "rig_path", PROPERTY_HINT_FILE, "*.rigexec"),
                 "set_rig_path", "get_rig_path");

    BIND_ENUM_CONSTANT(TYPE_BOOL);
    BIND_ENUM_CONSTANT(TYPE_INT);
    BIND_ENUM_CONSTANT(TYPE_FLOAT);
    BIND_ENUM_CONSTANT(TYPE_FLOAT2);
    BIND_ENUM_CONSTANT(TYPE_FLOAT3);
    BIND_ENUM_CONSTANT(TYPE_QUATF);
    BIND_ENUM_CONSTANT(TYPE_EVENT);
    BIND_ENUM_CONSTANT(OUTPUT_RIG_BINDING);
    BIND_ENUM_CONSTANT(OUTPUT_LAYER_DRIVE);
    BIND_ENUM_CONSTANT(OUTPUT_EVENT);
    BIND_ENUM_CONSTANT(OUTPUT_LOCOMOTION);
    BIND_ENUM_CONSTANT(PHASE_FIRE);
    BIND_ENUM_CONSTANT(PHASE_OPEN);
    BIND_ENUM_CONSTANT(PHASE_CLOSE);
    BIND_ENUM_CONSTANT(SENSOR_SIGHT);
    BIND_ENUM_CONSTANT(SENSOR_HEARING);
    BIND_ENUM_CONSTANT(SENSOR_NAV_QUERY);
    BIND_ENUM_CONSTANT(SENSOR_RAYCAST);
    BIND_ENUM_CONSTANT(SENSOR_PROXIMITY);
}

} // namespace godot
