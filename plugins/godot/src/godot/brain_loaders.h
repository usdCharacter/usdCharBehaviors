#ifndef USDBRAIN_GODOT_BRAIN_LOADERS_H
#define USDBRAIN_GODOT_BRAIN_LOADERS_H

/// Runtime loaders: load("res://x.brainexec") and load("res://x.rigexec")
/// straight from the files, for projects that ship the files unimported or
/// read them from user://. In the editor an imported file loads through its
/// import (a .res holding the same bytes) instead.

#include <godot_cpp/classes/resource_format_loader.hpp>

namespace godot {

class BrainExecLoader : public ResourceFormatLoader {
    GDCLASS(BrainExecLoader, ResourceFormatLoader)

public:
    PackedStringArray _get_recognized_extensions() const override;
    bool _handles_type(const StringName &type) const override;
    String _get_resource_type(const String &path) const override;
    /// A BrainProgram, or ERR_FILE_CANT_OPEN / ERR_FILE_CORRUPT (with
    /// brain_load's message pushed as an error).
    Variant _load(const String &path, const String &original_path, bool use_sub_threads,
                  int32_t cache_mode) const override;

protected:
    static void _bind_methods() {}
};

class RigExecLoader : public ResourceFormatLoader {
    GDCLASS(RigExecLoader, ResourceFormatLoader)

public:
    PackedStringArray _get_recognized_extensions() const override;
    bool _handles_type(const StringName &type) const override;
    String _get_resource_type(const String &path) const override;
    Variant _load(const String &path, const String &original_path, bool use_sub_threads,
                  int32_t cache_mode) const override;

protected:
    static void _bind_methods() {}
};

} // namespace godot

#endif
