#include "godot/brain_import_plugins.h"

#include "godot/brain_program.h"
#include "godot/rig_program.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace godot {

namespace {

PackedStringArray
One(const char *extension)
{
    PackedStringArray list;
    list.push_back(extension);
    return list;
}

Error
Fail(const String &source, const String &message, Error code)
{
    UtilityFunctions::push_error("usdBrain import of ", source, " failed: ", message);
    return code;
}

} // namespace

String
BrainExecImporter::_get_importer_name() const
{
    return "usdbrain.brainexec";
}

String
BrainExecImporter::_get_visible_name() const
{
    return "usdBrain Program";
}

int32_t
BrainExecImporter::_get_preset_count() const
{
    return 1;
}

String
BrainExecImporter::_get_preset_name(int32_t) const
{
    return "Default";
}

PackedStringArray
BrainExecImporter::_get_recognized_extensions() const
{
    return One("brainexec");
}

TypedArray<Dictionary>
BrainExecImporter::_get_import_options(const String &, int32_t) const
{
    TypedArray<Dictionary> options;
    Dictionary rig;
    rig["name"] = "rig_program";
    rig["default_value"] = String();
    rig["property_hint"] = int64_t(PROPERTY_HINT_FILE);
    rig["hint_string"] = "*.rigexec";
    options.push_back(rig);
    return options;
}

String
BrainExecImporter::_get_save_extension() const
{
    return "res";
}

String
BrainExecImporter::_get_resource_type() const
{
    return "BrainProgram";
}

float
BrainExecImporter::_get_priority() const
{
    return 1.0f;
}

int32_t
BrainExecImporter::_get_import_order() const
{
    return 0;
}

int32_t
BrainExecImporter::_get_format_version() const
{
    return 1;
}

bool
BrainExecImporter::_get_option_visibility(const String &, const StringName &,
                                          const Dictionary &) const
{
    return true;
}

bool
BrainExecImporter::_can_import_threaded() const
{
    return false;
}

Error
BrainExecImporter::_import(const String &source, const String &save_path,
                           const Dictionary &options, const TypedArray<String> &,
                           const TypedArray<String> &) const
{
    const PackedByteArray bytes = FileAccess::get_file_as_bytes(source);
    if (bytes.is_empty())
        return Fail(source, "the file is empty or cannot be read", ERR_FILE_CANT_OPEN);
    Ref<BrainProgram> program = BrainProgram::from_bytes(bytes);
    if (!program->is_valid())
        return Fail(source, program->get_load_error(), ERR_FILE_CORRUPT);

    const String rigPath = options.get("rig_program", String());
    Ref<RigProgram> rig;
    if (!rigPath.is_empty()) {
        // The raw .rigexec bytes, whatever imports them: the check is
        // against the file, with the rigExec this plugin embeds.
        const PackedByteArray rigBytes = FileAccess::get_file_as_bytes(rigPath);
        if (rigBytes.is_empty())
            return Fail(source, "the rig_program " + rigPath + " cannot be read",
                        ERR_FILE_NOT_FOUND);
        rig = RigProgram::from_bytes(rigBytes);
    }
    const String refused = program->check_rig(rig);
    if (!refused.is_empty())
        return Fail(source, refused, ERR_INVALID_DATA);
    program->set_rig_path(rigPath);
    return ResourceSaver::get_singleton()->save(program, save_path + String(".") +
                                                             _get_save_extension());
}

String
RigExecImporter::_get_importer_name() const
{
    return "usdbrain.rigexec";
}

String
RigExecImporter::_get_visible_name() const
{
    return "usdBrain Rig (rigExec)";
}

int32_t
RigExecImporter::_get_preset_count() const
{
    return 1;
}

String
RigExecImporter::_get_preset_name(int32_t) const
{
    return "Default";
}

PackedStringArray
RigExecImporter::_get_recognized_extensions() const
{
    return One("rigexec");
}

TypedArray<Dictionary>
RigExecImporter::_get_import_options(const String &, int32_t) const
{
    return TypedArray<Dictionary>();
}

String
RigExecImporter::_get_save_extension() const
{
    return "res";
}

String
RigExecImporter::_get_resource_type() const
{
    return "RigProgram";
}

float
RigExecImporter::_get_priority() const
{
    // Below the default 1.0: a project that also has usdRig's own Godot
    // addon keeps its importer for .rigexec unless the file is switched to
    // this one in the Import dock.
    return 0.5f;
}

int32_t
RigExecImporter::_get_import_order() const
{
    return 0;
}

int32_t
RigExecImporter::_get_format_version() const
{
    return 1;
}

bool
RigExecImporter::_get_option_visibility(const String &, const StringName &,
                                        const Dictionary &) const
{
    return true;
}

bool
RigExecImporter::_can_import_threaded() const
{
    return false;
}

Error
RigExecImporter::_import(const String &source, const String &save_path, const Dictionary &,
                         const TypedArray<String> &, const TypedArray<String> &) const
{
    const PackedByteArray bytes = FileAccess::get_file_as_bytes(source);
    if (bytes.is_empty())
        return Fail(source, "the file is empty or cannot be read", ERR_FILE_CANT_OPEN);
    Ref<RigProgram> rig = RigProgram::from_bytes(bytes);
    if (!rig->is_valid())
        return Fail(source, rig->get_load_error(), ERR_FILE_CORRUPT);
    return ResourceSaver::get_singleton()->save(rig, save_path + String(".") + _get_save_extension());
}

} // namespace godot
