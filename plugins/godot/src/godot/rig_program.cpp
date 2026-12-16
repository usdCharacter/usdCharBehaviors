#include "godot/rig_program.h"

#include "godot/variant_convert.h"

#include <godot_cpp/core/class_db.hpp>

using namespace usdbrain;

namespace godot {

Ref<RigProgram>
RigProgram::from_bytes(const PackedByteArray &bytes)
{
    Ref<RigProgram> rig;
    rig.instantiate();
    rig->set_data(bytes);
    return rig;
}

void
RigProgram::set_data(const PackedByteArray &bytes)
{
    _data = bytes;
    _tables.reset();
    _error = String();
    if (!bytes.is_empty()) {
        std::string error;
        _tables = RigRuntime::Open(bytes.ptr(), size_t(bytes.size()), &error);
        if (!_tables)
            _error = ToGodot(error);
    }
    emit_changed();
}

std::unique_ptr<RigRuntime>
RigProgram::open_runtime(std::string *error) const
{
    if (_data.is_empty()) {
        if (error)
            *error = "the RigProgram holds no data";
        return nullptr;
    }
    return RigRuntime::Open(_data.ptr(), size_t(_data.size()), error);
}

PackedStringArray
RigProgram::get_input_names() const
{
    PackedStringArray names;
    if (!_tables)
        return names;
    for (size_t i = 0; i < _tables->GetInputCount(); ++i)
        names.push_back(ToGodot(_tables->GetInputName(i)));
    return names;
}

PackedInt32Array
RigProgram::get_input_kinds() const
{
    PackedInt32Array kinds;
    if (!_tables)
        return kinds;
    for (size_t i = 0; i < _tables->GetInputCount(); ++i)
        kinds.push_back(int32_t(_tables->GetInputKind(i)));
    return kinds;
}

int64_t
RigProgram::find_input(const String &name) const
{
    return _tables ? IndexToInt(_tables->FindInput(ToStd(name))) : -1;
}

PackedStringArray
RigProgram::get_op_output_names() const
{
    PackedStringArray names;
    if (!_tables)
        return names;
    for (size_t i = 0; i < _tables->GetOpOutputCount(); ++i)
        names.push_back(ToGodot(_tables->GetOpOutputName(i)));
    return names;
}

PackedStringArray
RigProgram::get_joint_paths() const
{
    PackedStringArray names;
    if (!_tables)
        return names;
    for (size_t i = 0; i < _tables->GetJointCount(); ++i)
        names.push_back(ToGodot(_tables->GetJointPath(i)));
    return names;
}

int64_t
RigProgram::get_table_hash() const
{
    return _tables ? int64_t(_tables->GetTableHash()) : 0;
}

int64_t
RigProgram::get_runtime_format_version()
{
    return int64_t(RigRuntime::GetFormatVersion());
}

int64_t
RigProgram::get_runtime_registry_abi()
{
    return int64_t(RigRuntime::GetRegistryAbi());
}

void
RigProgram::_bind_methods()
{
    ClassDB::bind_static_method("RigProgram", D_METHOD("from_bytes", "bytes"),
                                &RigProgram::from_bytes);
    ClassDB::bind_static_method("RigProgram", D_METHOD("get_runtime_format_version"),
                                &RigProgram::get_runtime_format_version);
    ClassDB::bind_static_method("RigProgram", D_METHOD("get_runtime_registry_abi"),
                                &RigProgram::get_runtime_registry_abi);
    ClassDB::bind_method(D_METHOD("set_data", "bytes"), &RigProgram::set_data);
    ClassDB::bind_method(D_METHOD("get_data"), &RigProgram::get_data);
    ClassDB::bind_method(D_METHOD("is_valid"), &RigProgram::is_valid);
    ClassDB::bind_method(D_METHOD("get_load_error"), &RigProgram::get_load_error);
    ClassDB::bind_method(D_METHOD("get_input_names"), &RigProgram::get_input_names);
    ClassDB::bind_method(D_METHOD("get_input_kinds"), &RigProgram::get_input_kinds);
    ClassDB::bind_method(D_METHOD("find_input", "name"), &RigProgram::find_input);
    ClassDB::bind_method(D_METHOD("get_op_output_names"), &RigProgram::get_op_output_names);
    ClassDB::bind_method(D_METHOD("get_joint_paths"), &RigProgram::get_joint_paths);
    ClassDB::bind_method(D_METHOD("get_table_hash"), &RigProgram::get_table_hash);
    ADD_PROPERTY(PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data", PROPERTY_HINT_NONE, "",
                              PROPERTY_USAGE_STORAGE),
                 "set_data", "get_data");
}

} // namespace godot
