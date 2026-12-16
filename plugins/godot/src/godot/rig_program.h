#ifndef USDBRAIN_GODOT_RIG_PROGRAM_H
#define USDBRAIN_GODOT_RIG_PROGRAM_H

/// RigProgram: the importer's Resource for a .rigexec. It stores the file's
/// bytes and opens them once with rigExec::RigExecRuntimeReader to expose
/// the rig's tables (host inputs, published op outputs, joints, the table
/// hash a brain's pin is checked against). Every BrainCharacter opens its
/// own reader from the same bytes: a reader holds evaluated state.

#include "core/rig_runtime.h"

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <memory>
#include <string>

namespace godot {

class RigProgram : public Resource {
    GDCLASS(RigProgram, Resource)

public:
    static Ref<RigProgram> from_bytes(const PackedByteArray &bytes);

    void set_data(const PackedByteArray &bytes);
    PackedByteArray get_data() const { return _data; }

    bool is_valid() const { return bool(_tables); }
    /// The reader's message when the data was refused; "" otherwise.
    String get_load_error() const { return _error; }

    /// Host inputs: attribute paths and RigExecHostValueKind numbers, by index.
    PackedStringArray get_input_names() const;
    PackedInt32Array get_input_kinds() const;
    int64_t find_input(const String &name) const;
    /// Published op outputs, by index.
    PackedStringArray get_op_output_names() const;
    /// Joint paths, in the order the pose bridge reads them.
    PackedStringArray get_joint_paths() const;
    /// brain_hash_rig_table of the rig's tables (the bits of the uint64).
    int64_t get_table_hash() const;
    /// The .rigexec format version and op registry ABI of the embedded rigExec.
    static int64_t get_runtime_format_version();
    static int64_t get_runtime_registry_abi();

    /// A new reader over the data, for one character. Null with the
    /// reason when the data is invalid.
    std::unique_ptr<usdbrain::RigRuntime> open_runtime(std::string *error) const;
    /// The reader the tables were read from (never evaluated by a character).
    const usdbrain::RigRuntime *get_tables() const { return _tables.get(); }

protected:
    static void _bind_methods();

private:
    PackedByteArray _data;
    String _error;
    std::unique_ptr<usdbrain::RigRuntime> _tables;
};

} // namespace godot

#endif
