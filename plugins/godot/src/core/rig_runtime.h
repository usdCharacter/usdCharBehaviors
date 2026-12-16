#ifndef USDBRAIN_GODOT_CORE_RIG_RUNTIME_H
#define USDBRAIN_GODOT_CORE_RIG_RUNTIME_H

/// The rig side of a character: what the brain's rig callbacks write to,
/// what is evaluated after each tick, and where taps and joint poses are
/// read back. RigBackend is the seam the core drives (the tests drive a
/// mock); RigRuntime is the real one over the usdBrain package's rig
/// bridge, brain_rig_c.h, linked statically: the same C code the Unity and
/// Unreal plugins call, with brainRig's TapReader behind the taps. No Godot
/// header.

#include "brain_c.h"
#include "core/xform.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace usdbrain {

class ProgramInfo;

/// What CharacterCore needs of a rig. All calls come from the thread that
/// steps the character. Nothing throws.
class RigBackend {
public:
    virtual ~RigBackend();

    /// Host inputs the rig has; every index the brain writes is below it.
    virtual size_t GetInputCount() const = 0;

    /// Called once by CharacterCore::Create before the instance exists:
    /// check that \p program may run against this rig and resolve its
    /// taps. False with the reason refuses the character.
    virtual bool Bind(const ProgramInfo &program, std::string *error) = 0;

    /// set_rig_input, reset_rig_input and commit_rig_inputs of brain_host,
    /// forwarded as they arrive inside brain_tick.
    virtual bool SetInput(uint32_t input, uint8_t hostKind, const void *value) = 0;
    virtual bool ResetInput(uint32_t input) = 0;
    virtual void Commit() = 0;

    /// Evaluates the rig after a tick. False when the evaluation failed;
    /// the last good poses stay readable.
    virtual bool Evaluate() = 0;
    /// Feeds every tap of the bound program from the last evaluation and
    /// returns how many values were fed.
    virtual size_t FeedTaps(brain_instance *brain) = 0;

    /// Joints, in a fixed order for the life of the backend.
    virtual size_t GetJointCount() const = 0;
    /// The joint's path (e.g. "/Ball/Rig/Joints/Root").
    virtual const std::string &GetJointPath(size_t joint) const = 0;
    /// Every joint's asset-space pose as of the last evaluation, converted
    /// from the rig's space; \p out holds GetJointCount entries. False
    /// when there is no evaluation to read.
    virtual bool ReadJointPoses(const RigSpace &space, Xform *out) = 0;

    /// The last error message (evaluation or a refused write); empty for none.
    virtual const std::string &GetLastError() const = 0;
};

/// A .rigexec opened through brain_rig_c (rigExec's runtime reader, with
/// the builtin op libraries registered). One per character: a rig holds the
/// evaluated state.
class RigRuntime final : public RigBackend {
private:
    /// Passkey: only the factory can name it, so only Create constructs.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// Use Open.
    explicit RigRuntime(_FactoryTag);

    /// Opens \p bytes (brain_rig_open). The process-wide op registry is set
    /// up the first time, under brain_rig_c's lock. Null with the library's
    /// message in \p error.
    static std::unique_ptr<RigRuntime>
    Open(const uint8_t *bytes, size_t size, std::string *error);

    ~RigRuntime() override;

    /// The .rigexec format version and op registry ABI of the rigExec this
    /// plugin embeds: what a program's rig pin must equal.
    static uint32_t GetFormatVersion();
    static uint32_t GetRegistryAbi();

    /// Host inputs, by index: name and RigExecHostValueKind number.
    size_t GetInputCount() const override { return _inputNames.size(); }
    const std::string &GetInputName(size_t input) const { return _inputNames[input]; }
    uint8_t GetInputKind(size_t input) const { return _inputKinds[input]; }
    uint32_t FindInput(const std::string &name) const;
    /// Published op outputs, by index.
    size_t GetOpOutputCount() const { return _opOutputNames.size(); }
    const std::string &GetOpOutputName(size_t output) const { return _opOutputNames[output]; }

    /// brain_hash_rig_table over the host inputs and op outputs.
    uint64_t GetTableHash() const { return _tableHash; }

    /// The import-time check: brain_program_check_rig with this rig's
    /// table hash and this build's versions. False with the C API's
    /// message.
    bool CheckProgram(const ProgramInfo &program, std::string *error) const;

    /// Resolves \p program's taps against the published op outputs
    /// (brain_rig_bind_taps, with brainRig's TapReader and its conversion
    /// table). False with a message naming the tap when an output index is
    /// past the outputs or its type cannot become the tap's value type.
    /// Allocates; call at bind time.
    bool BindTaps(const ProgramInfo &program, std::string *error);

    /// CheckProgram, then BindTaps.
    bool Bind(const ProgramInfo &program, std::string *error) override;
    bool SetInput(uint32_t input, uint8_t hostKind, const void *value) override;
    bool ResetInput(uint32_t input) override;
    void Commit() override;
    bool Evaluate() override;
    size_t FeedTaps(brain_instance *brain) override;
    size_t GetJointCount() const override { return _jointPaths.size(); }
    const std::string &GetJointPath(size_t joint) const override { return _jointPaths[joint]; }
    bool ReadJointPoses(const RigSpace &space, Xform *out) override;
    const std::string &GetLastError() const override { return _lastError; }

    /// Refused writes and resets since Open.
    size_t GetFailureCount() const;

    struct Impl;

private:
    std::unique_ptr<Impl> _impl;
    std::vector<std::string> _inputNames;
    std::vector<uint8_t> _inputKinds;
    std::vector<std::string> _opOutputNames;
    std::vector<std::string> _jointPaths;
    uint64_t _tableHash = 0;
    std::string _lastError;
};

} // namespace usdbrain

#endif
