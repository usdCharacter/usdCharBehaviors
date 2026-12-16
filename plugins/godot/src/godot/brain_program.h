#ifndef USDBRAIN_GODOT_BRAIN_PROGRAM_H
#define USDBRAIN_GODOT_BRAIN_PROGRAM_H

/// BrainProgram: the importer's Resource for a .brainexec. It stores the
/// file's bytes (the "data" property, saved with the resource) and loads
/// them through brain_load whenever they are set, exposing the program's
/// tables for scripts, the inspector and the other plugin classes.

#include "core/program_info.h"

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <memory>

namespace godot {

class BrainProgram : public Resource {
    GDCLASS(BrainProgram, Resource)

public:
    /// brain_value_type.
    enum ValueType {
        TYPE_BOOL = BRAIN_BOOL,
        TYPE_INT = BRAIN_INT,
        TYPE_FLOAT = BRAIN_FLOAT,
        TYPE_FLOAT2 = BRAIN_FLOAT2,
        TYPE_FLOAT3 = BRAIN_FLOAT3,
        TYPE_QUATF = BRAIN_QUATF,
        TYPE_EVENT = BRAIN_EVENT,
    };
    /// brain_output_kind.
    enum OutputKind {
        OUTPUT_RIG_BINDING = BRAIN_OUTPUT_RIG_BINDING,
        OUTPUT_LAYER_DRIVE = BRAIN_OUTPUT_LAYER_DRIVE,
        OUTPUT_EVENT = BRAIN_OUTPUT_EVENT,
        OUTPUT_LOCOMOTION = BRAIN_OUTPUT_LOCOMOTION,
    };
    /// brain_event_phase.
    enum EventPhase {
        PHASE_FIRE = BRAIN_PHASE_FIRE,
        PHASE_OPEN = BRAIN_PHASE_OPEN,
        PHASE_CLOSE = BRAIN_PHASE_CLOSE,
    };
    /// The sensor kinds the program numbers (brain::SensorKind).
    enum SensorKind {
        SENSOR_SIGHT = 0,
        SENSOR_HEARING = 1,
        SENSOR_NAV_QUERY = 2,
        SENSOR_RAYCAST = 3,
        SENSOR_PROXIMITY = 4,
    };

    /// A BrainProgram loaded from .brainexec bytes; check is_valid().
    static Ref<BrainProgram> from_bytes(const PackedByteArray &bytes);

    void set_data(const PackedByteArray &bytes);
    PackedByteArray get_data() const { return _data; }
    /// The .rigexec this program was checked against at import ("" for none).
    void set_rig_path(const String &path) { _rigPath = path; }
    String get_rig_path() const { return _rigPath; }

    bool is_valid() const { return bool(_info); }
    /// brain_load's message when the data was refused; "" otherwise.
    String get_load_error() const { return _error; }

    double get_tick_rate() const;
    int64_t get_seed() const;
    /// The rig pin: table hash (0 for a program bound to no rig, the bits of
    /// the uint64 otherwise), .rigexec format and op registry ABI.
    int64_t get_rig_hash() const;
    int64_t get_rigexec_format() const;
    int64_t get_registry_abi() const;

    PackedStringArray get_channel_names() const;
    int64_t find_channel(const String &label) const;
    int64_t get_channel_type(int64_t channel) const;
    bool is_channel_out(int64_t channel) const;
    PackedStringArray get_source_names() const;
    int64_t find_source(const String &label) const;
    PackedStringArray get_tap_names() const;
    /// {label, rig_output, slot, type} of tap \p tap; empty out of range.
    Dictionary get_tap_info(int64_t tap) const;
    PackedStringArray get_output_names() const;
    int64_t find_output(const String &label) const;
    int64_t get_output_kind(int64_t output) const;
    /// The outputs of kind OUTPUT_EVENT, by name.
    PackedStringArray get_event_names() const;
    PackedStringArray get_sensor_names() const;
    /// {label, kind, range, fov, origin_input, result_type, period_ticks,
    /// filter_tags} of sensor \p sensor; empty out of range.
    Dictionary get_sensor_info(int64_t sensor) const;
    PackedStringArray get_slot_names() const;
    int64_t find_slot(const String &label) const;
    int64_t get_slot_type(int64_t slot) const;
    PackedStringArray get_machine_names() const;
    PackedStringArray get_state_names() const;
    /// Everything above in one Dictionary, for the inspector and tools.
    Dictionary describe() const;

    /// The importer's rig check: "" when this program may run against
    /// \p rig with the rigExec this plugin embeds (brain_hash_rig_table of
    /// the rig's tables, then brain_program_check_rig), else the reason. A
    /// null \p rig checks that the program was compiled against no rig.
    String check_rig(const Ref<class RigProgram> &rig) const;

    /// The loaded program for the other plugin classes; null when invalid.
    const std::shared_ptr<const usdbrain::ProgramInfo> &get_info() const { return _info; }

protected:
    static void _bind_methods();

private:
    PackedByteArray _data;
    String _rigPath;
    String _error;
    std::shared_ptr<const usdbrain::ProgramInfo> _info;
};

} // namespace godot

VARIANT_ENUM_CAST(BrainProgram::ValueType);
VARIANT_ENUM_CAST(BrainProgram::OutputKind);
VARIANT_ENUM_CAST(BrainProgram::EventPhase);
VARIANT_ENUM_CAST(BrainProgram::SensorKind);

#endif
