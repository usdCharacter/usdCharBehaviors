#include "godot/brain_loaders.h"

#include "godot/brain_program.h"
#include "godot/rig_program.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace godot {

PackedStringArray
BrainExecLoader::_get_recognized_extensions() const
{
    PackedStringArray extensions;
    extensions.push_back("brainexec");
    return extensions;
}

bool
BrainExecLoader::_handles_type(const StringName &type) const
{
    return type == StringName("BrainProgram") || type == StringName("Resource");
}

String
BrainExecLoader::_get_resource_type(const String &path) const
{
    return path.get_extension().to_lower() == "brainexec" ? String("BrainProgram") : String();
}

Variant
BrainExecLoader::_load(const String &path, const String &, bool, int32_t) const
{
    if (!FileAccess::file_exists(path))
        return Variant(int64_t(ERR_FILE_NOT_FOUND));
    const PackedByteArray bytes = FileAccess::get_file_as_bytes(path);
    if (bytes.is_empty())
        return Variant(int64_t(ERR_FILE_CANT_OPEN));
    Ref<BrainProgram> program = BrainProgram::from_bytes(bytes);
    if (!program->is_valid()) {
        UtilityFunctions::push_error("usdBrain: ", path, ": ", program->get_load_error());
        return Variant(int64_t(ERR_FILE_CORRUPT));
    }
    return program;
}

PackedStringArray
RigExecLoader::_get_recognized_extensions() const
{
    PackedStringArray extensions;
    extensions.push_back("rigexec");
    return extensions;
}

bool
RigExecLoader::_handles_type(const StringName &type) const
{
    return type == StringName("RigProgram") || type == StringName("Resource");
}

String
RigExecLoader::_get_resource_type(const String &path) const
{
    return path.get_extension().to_lower() == "rigexec" ? String("RigProgram") : String();
}

Variant
RigExecLoader::_load(const String &path, const String &, bool, int32_t) const
{
    if (!FileAccess::file_exists(path))
        return Variant(int64_t(ERR_FILE_NOT_FOUND));
    const PackedByteArray bytes = FileAccess::get_file_as_bytes(path);
    if (bytes.is_empty())
        return Variant(int64_t(ERR_FILE_CANT_OPEN));
    Ref<RigProgram> rig = RigProgram::from_bytes(bytes);
    if (!rig->is_valid()) {
        UtilityFunctions::push_error("usdBrain: ", path, ": ", rig->get_load_error());
        return Variant(int64_t(ERR_FILE_CORRUPT));
    }
    return rig;
}

} // namespace godot
