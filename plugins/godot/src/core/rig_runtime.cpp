#include "core/rig_runtime.h"

#include "core/program_info.h"

#include "brain_rig_c.h"

namespace usdbrain {

RigBackend::~RigBackend() = default;

struct RigRuntime::Impl {
    brain_rig *rig = nullptr;
    bool evaluated = false;
    /// The joint matrices of the last evaluation, copied out of the rig's
    /// own storage: 16 floats per joint, sized at Open.
    std::vector<float> matrices;
    /// brain_rig_failure_count when the last refusal was taken over.
    uint64_t failuresSeen = 0;

    ~Impl() { brain_rig_close(rig); }
};

namespace {

/// The C API's error text, which is freed.
std::string
Take(char *error, const char *fallback)
{
    return TakeCString(error, fallback);
}

} // namespace

RigRuntime::RigRuntime(_FactoryTag) : _impl(std::make_unique<Impl>())
{
}

RigRuntime::~RigRuntime() = default;

uint32_t
RigRuntime::GetFormatVersion()
{
    return brain_rig_rigexec_format();
}

uint32_t
RigRuntime::GetRegistryAbi()
{
    return brain_rig_registry_abi();
}

std::unique_ptr<RigRuntime>
RigRuntime::Open(const uint8_t *bytes, size_t size, std::string *error)
{
    auto rig = std::make_unique<RigRuntime>(_FactoryTag(0));
    char *cError = nullptr;
    // brain_rig_open evaluates the rig once at its bake-time defaults:
    // the joint list is fixed and there is a rest pose before the first
    // tick.
    rig->_impl->rig = brain_rig_open(bytes, size, &cError);
    if (!rig->_impl->rig) {
        const std::string why = Take(cError, "the .rigexec was refused");
        if (error)
            *error = why;
        return nullptr;
    }
    brain_free_string(cError);
    brain_rig *r = rig->_impl->rig;
    const uint32_t inputs = brain_rig_host_input_count(r);
    rig->_inputNames.resize(inputs);
    rig->_inputKinds.resize(inputs);
    for (uint32_t i = 0; i < inputs; ++i) {
        rig->_inputNames[i] = brain_rig_host_input_name(r, i);
        rig->_inputKinds[i] = brain_rig_host_input_kind(r, i);
    }
    const uint32_t outputs = brain_rig_op_output_count(r);
    rig->_opOutputNames.resize(outputs);
    for (uint32_t i = 0; i < outputs; ++i)
        rig->_opOutputNames[i] = brain_rig_op_output_name(r, i);
    rig->_tableHash = brain_rig_table_hash(r);
    const uint32_t joints = brain_rig_joint_count(r);
    for (uint32_t j = 0; j < joints; ++j)
        rig->_jointPaths.push_back(brain_rig_joint_path(r, j));
    rig->_impl->matrices.assign(size_t(joints) * 16, 0.0f);
    rig->_impl->evaluated = true;
    return rig;
}

uint32_t
RigRuntime::FindInput(const std::string &name) const
{
    return brain_rig_find_host_input(_impl->rig, name.c_str());
}

bool
RigRuntime::CheckProgram(const ProgramInfo &program, std::string *error) const
{
    char *cError = nullptr;
    if (brain_rig_check_program(_impl->rig, program.Get(), &cError))
        return true;
    const std::string why = Take(cError, "the program does not fit this rig");
    if (error)
        *error = why;
    return false;
}

bool
RigRuntime::BindTaps(const ProgramInfo &program, std::string *error)
{
    char *cError = nullptr;
    if (brain_rig_bind_taps(_impl->rig, program.Get(), &cError))
        return true;
    const std::string why = Take(cError, "the taps do not fit this rig");
    if (error)
        *error = why;
    return false;
}

bool
RigRuntime::Bind(const ProgramInfo &program, std::string *error)
{
    return CheckProgram(program, error) && BindTaps(program, error);
}

size_t
RigRuntime::GetFailureCount() const
{
    return size_t(brain_rig_failure_count(_impl->rig));
}

namespace {

/// The rig's last refusal, taken over once per refusal so the step
/// allocates only when something was refused.
void
NoteRefusal(RigRuntime::Impl &impl, std::string *lastError)
{
    const uint64_t failures = brain_rig_failure_count(impl.rig);
    if (failures == impl.failuresSeen)
        return;
    impl.failuresSeen = failures;
    *lastError = brain_rig_last_error(impl.rig);
}

} // namespace

bool
RigRuntime::SetInput(uint32_t input, uint8_t hostKind, const void *value)
{
    if (brain_rig_set_input(_impl->rig, input, hostKind, value))
        return true;
    NoteRefusal(*_impl, &_lastError);
    return false;
}

bool
RigRuntime::ResetInput(uint32_t input)
{
    if (brain_rig_reset_input(_impl->rig, input))
        return true;
    NoteRefusal(*_impl, &_lastError);
    return false;
}

void
RigRuntime::Commit()
{
    brain_rig_commit_inputs(_impl->rig);
}

bool
RigRuntime::Evaluate()
{
    Impl &impl = *_impl;
    char *cError = nullptr;
    if (!brain_rig_execute(impl.rig, &cError)) {
        _lastError = Take(cError, "rig evaluation failed");
        impl.evaluated = false;
        return false;
    }
    // Windowed operations (secondary motion, cloth) keep the frames a game
    // loop advanced through: every Evaluate is one fixed step.
    brain_rig_push_history(impl.rig);
    impl.evaluated = true;
    return true;
}

size_t
RigRuntime::FeedTaps(brain_instance *brain)
{
    if (!_impl->evaluated)
        return 0;
    return brain_rig_feed_taps(_impl->rig, brain, nullptr);
}

bool
RigRuntime::ReadJointPoses(const RigSpace &space, Xform *out)
{
    Impl &impl = *_impl;
    if (!impl.evaluated)
        return false;
    // Copied from the rig's own storage: no allocation here. rigExec's
    // Execute and its joint matrix accessor, which brain_rig_execute
    // calls, still allocate inside rigExec.
    const uint32_t joints = uint32_t(_jointPaths.size());
    if (brain_rig_joint_pose_matrices_f(impl.rig, impl.matrices.data(), joints) != joints)
        return false;
    for (uint32_t j = 0; j < joints; ++j)
        out[j] = XformFromRig(impl.matrices.data() + size_t(j) * 16, space);
    return true;
}

} // namespace usdbrain
