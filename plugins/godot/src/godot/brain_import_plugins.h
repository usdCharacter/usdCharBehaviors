#ifndef USDBRAIN_GODOT_BRAIN_IMPORT_PLUGINS_H
#define USDBRAIN_GODOT_BRAIN_IMPORT_PLUGINS_H

/// The editor importers (registered at the editor level only; compiled
/// only with USDBRAIN_GODOT_WITH_EDITOR). addons/usdbrain/plugin.gd adds
/// them when the plugin is enabled in Project Settings.
///
/// BrainExecImporter turns a .brainexec into a BrainProgram. It checks the
/// rig at import time, not at play time: the "rig_program" import option
/// names the paired .rigexec, which is opened with the embedded rigExec,
/// its tables hashed with brain_hash_rig_table and checked with
/// brain_program_check_rig. A refused check fails the import with the C
/// API's message. A program compiled against no rig imports without a rig;
/// one compiled against a rig fails until the option names one. The check
/// itself is BrainProgram::check_rig, which scripts can call too.
///
/// RigExecImporter turns a .rigexec into a RigProgram, failing the import
/// when rigExec refuses the file.

#include <godot_cpp/classes/editor_import_plugin.hpp>

namespace godot {

class BrainExecImporter : public EditorImportPlugin {
    GDCLASS(BrainExecImporter, EditorImportPlugin)

public:
    String _get_importer_name() const override;
    String _get_visible_name() const override;
    int32_t _get_preset_count() const override;
    String _get_preset_name(int32_t preset) const override;
    PackedStringArray _get_recognized_extensions() const override;
    TypedArray<Dictionary> _get_import_options(const String &path, int32_t preset) const override;
    String _get_save_extension() const override;
    String _get_resource_type() const override;
    float _get_priority() const override;
    int32_t _get_import_order() const override;
    int32_t _get_format_version() const override;
    bool _get_option_visibility(const String &path, const StringName &option,
                                const Dictionary &options) const override;
    Error _import(const String &source, const String &save_path, const Dictionary &options,
                  const TypedArray<String> &platform_variants,
                  const TypedArray<String> &gen_files) const override;
    bool _can_import_threaded() const override;

protected:
    static void _bind_methods() {}
};

class RigExecImporter : public EditorImportPlugin {
    GDCLASS(RigExecImporter, EditorImportPlugin)

public:
    String _get_importer_name() const override;
    String _get_visible_name() const override;
    int32_t _get_preset_count() const override;
    String _get_preset_name(int32_t preset) const override;
    PackedStringArray _get_recognized_extensions() const override;
    TypedArray<Dictionary> _get_import_options(const String &path, int32_t preset) const override;
    String _get_save_extension() const override;
    String _get_resource_type() const override;
    float _get_priority() const override;
    int32_t _get_import_order() const override;
    int32_t _get_format_version() const override;
    bool _get_option_visibility(const String &path, const StringName &option,
                                const Dictionary &options) const override;
    Error _import(const String &source, const String &save_path, const Dictionary &options,
                  const TypedArray<String> &platform_variants,
                  const TypedArray<String> &gen_files) const override;
    bool _can_import_threaded() const override;

protected:
    static void _bind_methods() {}
};

} // namespace godot

#endif
