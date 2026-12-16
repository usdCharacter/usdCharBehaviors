#include "brain_rig_c.h"
#include "brain_c_internal.h"

#include "brainBinary/program.h"
#include "brainBinary/value.h"
#include "brainRig/jointAngles.h"
#include "brainRig/rigBinding.h"
#include "brainRigOps/ops.h"

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

/// brain_rig_c: the C API over rigExec's runtime reader and brainRig. It is
/// compiled into the brain_rig_c library with brain_c.cpp (which it calls
/// through brain_c.h) and reaches a brain_program's C++ Program through
/// brain_c_internal.h. Every entry point tolerates null handles and
/// out-of-range indices, and no C++ exception leaves it.

namespace {

const char kThrew[] = "an internal error was thrown";

void
SetError(char **error, const std::string &text) noexcept
{
    if (!error)
        return;
    *error = nullptr;
    char *copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (copy)
        std::memcpy(copy, text.c_str(), text.size() + 1);
    *error = copy;
}

void
SetErrorLiteral(char **error, const char *text) noexcept
{
    if (!error)
        return;
    const size_t size = std::strlen(text) + 1;
    char *copy = static_cast<char *>(std::malloc(size));
    if (copy)
        std::memcpy(copy, text, size);
    *error = copy;
}

void
ClearError(char **error) noexcept
{
    if (error)
        *error = nullptr;
}

/// The message of a caught exception, for the catch-all blocks.
void
SetCaught(char **error) noexcept
{
    try {
        throw;
    } catch (const std::bad_alloc &) {
        SetErrorLiteral(error, "out of memory");
    } catch (const std::exception &e) {
        SetErrorLiteral(error, e.what());
    } catch (...) {
        SetErrorLiteral(error, kThrew);
    }
}

/// The text of a brain_c error string, which is freed.
std::string
TakeError(char *error, const char *fallback)
{
    std::string text = error ? error : fallback;
    brain_free_string(error);
    return text;
}

/// The size of the first brain_host, which ended with move_capsule.
constexpr size_t kFirstHostSize =
    offsetof(brain_host, move_capsule) + sizeof(brain_host::move_capsule);

brain_value
ToC(const brain::Value &value)
{
    brain_value v;
    std::memset(&v, 0, sizeof(v));
    v.type = uint8_t(value.type);
    v.i = value.i;
    std::memcpy(v.f, value.f, sizeof(v.f));
    return v;
}

/// Row-major, each element widened exactly.
void
CopyMatrix(const rigExec::RrMat4r &matrix, double *out)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = double(matrix._mtx[r][c]);
}

std::mutex &
RegistryMutex()
{
    static std::mutex mutex;
    return mutex;
}

/// Builds the registry when nothing has; with \p strict, also fails when
/// it lacks a library \p libraries asks for.
bool
EnsureRegistry(uint32_t libraries, bool strict, std::string *error)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    rigExec::RigExecRegistryInit more;
    if (libraries & BRAIN_RIG_OPS_BLEND)
        more.opLibraries.push_back(brainRigOps::BrainRigOpsLibrary());
    if (!rigExec::RigExecEnsureBuiltinRegistry(error, &more))
        return false;
    if (strict && (libraries & BRAIN_RIG_OPS_BLEND) &&
        !brainRigOps::ClipPlayerOp().IsValid()) {
        if (error)
            *error = "rigExec's op registry was built without brainRigOps' blend "
                     "ops, by another library of this process; it cannot gain "
                     "them later";
        return false;
    }
    return true;
}

} // namespace

struct brain_rig {
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader;
    std::unique_ptr<brain::RigHost> rigHost;
    brain_host inner; // zeroed when there is none

    std::vector<std::string> inputNames;
    std::vector<uint8_t> inputKinds;
    std::vector<std::string> outputNames;
    uint64_t tableHash = 0;

    std::vector<std::string> jointPaths;
    std::vector<uint32_t> jointParents;
    std::vector<double> pose; // 16 per joint, the last good evaluation's
    std::vector<double> rest; // 16 per joint, valid while restCurrent
    bool restCurrent = false;

    std::unique_ptr<brain::TapReader> taps;
    size_t tapCount = 0;
};

struct brain_rig_driver {
    brain_rig *rig = nullptr;
    brain_instance *brain = nullptr;
    uint32_t tapsFed = 0;

    ~brain_rig_driver() { brain_destroy(brain); }
};

struct brain_rig_joint_angles {
    std::unique_ptr<brain::JointAngleReader> reader;
    std::vector<double> angles; // publish's scratch, one per joint
};

namespace {

/// Copies the reader's matrices into \p out by joint index, matching by
/// path if the reader lists other joints than at open (it does not today).
void
CopyJoints(const brain_rig &rig,
           const std::vector<rigExec::RigExecRuntimeJointMatrix> &joints,
           std::vector<double> *out)
{
    const size_t count = rig.jointPaths.size();
    for (size_t j = 0; j < count; ++j) {
        double *m = out->data() + j * 16;
        if (j < joints.size() && joints[j].path == rig.jointPaths[j]) {
            CopyMatrix(joints[j].matrix, m);
            continue;
        }
        for (const rigExec::RigExecRuntimeJointMatrix &joint : joints)
            if (joint.path == rig.jointPaths[j]) {
                CopyMatrix(joint.matrix, m);
                break;
            }
    }
}

void
RefreshRest(brain_rig &rig)
{
    if (rig.restCurrent)
        return;
    CopyJoints(rig, rig.reader->GetJointRestMatrices(), &rig.rest);
    rig.restCurrent = true;
}

template <class Real>
uint32_t
WriteMatrices(const std::vector<double> &from, size_t joints, Real *out,
              uint32_t capJoints)
{
    if (out) {
        const size_t n = std::min<size_t>(joints, capJoints) * 16;
        for (size_t k = 0; k < n; ++k)
            out[k] = Real(from[k]);
    }
    return uint32_t(joints);
}

// The host brain_rig_make_host hands out: rig writes to the reader through
// RigHost, then to the inner host's rig callbacks as observers; the rest
// to the inner host.
int BRAIN_C_CALL
HostSetRigInput(void *ctx, uint32_t input, uint8_t hostKind, const void *value)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    const bool ok = rig->rigHost->SetRigInput(input, hostKind, value);
    if (rig->inner.set_rig_input)
        rig->inner.set_rig_input(rig->inner.ctx, input, hostKind, value);
    return ok ? 1 : 0;
}

int BRAIN_C_CALL
HostResetRigInput(void *ctx, uint32_t input)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    const bool ok = rig->rigHost->ResetRigInput(input);
    if (rig->inner.reset_rig_input)
        rig->inner.reset_rig_input(rig->inner.ctx, input);
    return ok ? 1 : 0;
}

void BRAIN_C_CALL
HostCommitRigInputs(void *ctx)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    rig->rigHost->CommitRigInputs();
    if (rig->inner.commit_rig_inputs)
        rig->inner.commit_rig_inputs(rig->inner.ctx);
}

int BRAIN_C_CALL
HostQuerySensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    const brain_host &inner = static_cast<brain_rig *>(ctx)->inner;
    return inner.query_sensor ? inner.query_sensor(inner.ctx, sensor, result, confidence)
                              : 0;
}

void BRAIN_C_CALL
HostEmitEvent(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
              size_t payloadCount)
{
    const brain_host &inner = static_cast<brain_rig *>(ctx)->inner;
    if (inner.emit_event)
        inner.emit_event(inner.ctx, event, phase, payload, payloadCount);
}

void BRAIN_C_CALL
HostMoveCapsule(void *ctx, const float velocity[3], float dt)
{
    const brain_host &inner = static_cast<brain_rig *>(ctx)->inner;
    if (inner.move_capsule)
        inner.move_capsule(inner.ctx, velocity, dt);
}

void BRAIN_C_CALL
HostMoveCapsuleOutput(void *ctx, uint32_t output, const float velocity[3], float dt)
{
    const brain_host &inner = static_cast<brain_rig *>(ctx)->inner;
    if (inner.move_capsule_output)
        inner.move_capsule_output(inner.ctx, output, velocity, dt);
    else if (inner.move_capsule)
        inner.move_capsule(inner.ctx, velocity, dt);
}

void BRAIN_C_CALL
HostDragReleased(void *ctx, uint32_t rigInput, const brain_value *value,
                 uint8_t commit)
{
    const brain_host &inner = static_cast<brain_rig *>(ctx)->inner;
    if (inner.drag_released)
        inner.drag_released(inner.ctx, rigInput, value, commit);
}

/// A copy of the first struct_size bytes of \p host, with every callback
/// that does not lie wholly inside them NULL.
brain_host
CopyHost(const brain_host *host)
{
    brain_host copy;
    std::memset(&copy, 0, sizeof(copy));
    if (!host || host->struct_size < sizeof(uint32_t))
        return copy;
    const size_t given = host->struct_size;
    std::memcpy(&copy, host, std::min(given, sizeof(copy)));
    const auto within = [given](size_t offset, size_t size) {
        return offset + size <= given;
    };
#define BRAIN_RIG_KEEP(member)                                                  \
    if (!within(offsetof(brain_host, member), sizeof(brain_host::member)))     \
        copy.member = nullptr;
    BRAIN_RIG_KEEP(set_rig_input)
    BRAIN_RIG_KEEP(reset_rig_input)
    BRAIN_RIG_KEEP(commit_rig_inputs)
    BRAIN_RIG_KEEP(query_sensor)
    BRAIN_RIG_KEEP(emit_event)
    BRAIN_RIG_KEEP(move_capsule)
    BRAIN_RIG_KEEP(drag_released)
    BRAIN_RIG_KEEP(move_capsule_output)
#undef BRAIN_RIG_KEEP
    if (!within(offsetof(brain_host, ctx), sizeof(void *)))
        copy.ctx = nullptr;
    copy.struct_size = uint32_t(sizeof(copy));
    return copy;
}

/// JointAngleReader's RigInputFn over brain_get_last_rig_write: the Float
/// the brain last wrote.
bool
LastRigWrite(void *ctx, uint32_t rigInput, double *value)
{
    brain_value v;
    if (!brain_get_last_rig_write(static_cast<const brain_instance *>(ctx),
                                  rigInput, &v) ||
        v.type != BRAIN_FLOAT)
        return false;
    *value = double(v.f[0]);
    return true;
}

} // namespace

extern "C" {

uint32_t BRAIN_C_CALL
brain_rig_api_version(void)
{
    return BRAIN_RIG_C_API_VERSION;
}

uint32_t BRAIN_C_CALL
brain_rig_rigexec_format(void)
{
    return uint32_t(rigExec::RigExecFormatVersion);
}

uint32_t BRAIN_C_CALL
brain_rig_registry_abi(void)
{
    return uint32_t(rigExec::kRigExecRegistryAbiVersion);
}

int BRAIN_C_CALL
brain_rig_init_registry(uint32_t op_libraries, char **error)
{
    ClearError(error);
    try {
        std::string why;
        if (EnsureRegistry(op_libraries, true, &why))
            return 1;
        SetError(error, why.empty() ? std::string("rigExec's op registry could not be built")
                                    : why);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

brain_rig *BRAIN_C_CALL
brain_rig_open(const uint8_t *bytes, size_t size, char **error)
{
    ClearError(error);
    try {
        if (!bytes || size == 0) {
            SetErrorLiteral(error, "no .rigexec bytes were given");
            return nullptr;
        }
        std::string why;
        if (!EnsureRegistry(BRAIN_RIG_OPS_BLEND, false, &why)) {
            SetError(error, "rigExec's op registry could not be built: " + why);
            return nullptr;
        }
        std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
            rigExec::RigExecRuntimeReader::Open(bytes, size, &why);
        if (!reader) {
            SetError(error, why.empty() ? std::string("the .rigexec was refused")
                                        : "the .rigexec was refused: " + why);
            return nullptr;
        }
        if (!reader->Execute(&why)) {
            SetError(error, "the rig's first evaluation failed: " + why);
            return nullptr;
        }
        auto rig = std::make_unique<brain_rig>();
        std::memset(&rig->inner, 0, sizeof(rig->inner));
        rig->reader = std::move(reader);
        rig->rigHost = std::make_unique<brain::RigHost>(rig->reader.get());

        const brain::RigTable table = brain::MakeRigTable(*rig->reader);
        for (const brain::RigTable::Input &input : table.inputs) {
            rig->inputNames.push_back(input.name);
            rig->inputKinds.push_back(input.hostKind);
        }
        rig->outputNames = table.opOutputs;
        rig->tableHash = brain::MakeRigPin(table).tableHash;

        const std::vector<rigExec::RigExecRuntimeJointMatrix> joints =
            rig->reader->GetJointPoseMatrices();
        for (const rigExec::RigExecRuntimeJointMatrix &joint : joints)
            rig->jointPaths.push_back(joint.path);
        rig->jointParents.assign(joints.size(), BRAIN_NONE);
        for (size_t j = 0; j < joints.size(); ++j) {
            const std::string &path = rig->jointPaths[j];
            size_t best = 0;
            for (size_t k = 0; k < joints.size(); ++k) {
                const std::string &other = rig->jointPaths[k];
                if (k == j || other.size() >= path.size() || other.size() <= best)
                    continue;
                if (path.compare(0, other.size(), other) == 0 &&
                    (path[other.size()] == '/' || other == "/")) {
                    best = other.size();
                    rig->jointParents[j] = uint32_t(k);
                }
            }
        }
        rig->pose.assign(joints.size() * 16, 0.0);
        rig->rest.assign(joints.size() * 16, 0.0);
        CopyJoints(*rig, joints, &rig->pose);
        return rig.release();
    } catch (...) {
        SetCaught(error);
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_rig_close(brain_rig *rig)
{
    try {
        delete rig;
    } catch (...) {
    }
}

uint32_t BRAIN_C_CALL
brain_rig_host_input_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->inputNames.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_host_input_name(const brain_rig *rig, uint32_t input)
{
    return rig && input < rig->inputNames.size() ? rig->inputNames[input].c_str()
                                                 : nullptr;
}

uint8_t BRAIN_C_CALL
brain_rig_host_input_kind(const brain_rig *rig, uint32_t input)
{
    return rig && input < rig->inputKinds.size() ? rig->inputKinds[input]
                                                 : uint8_t(0xff);
}

uint32_t BRAIN_C_CALL
brain_rig_find_host_input(const brain_rig *rig, const char *name)
{
    if (!rig || !name)
        return BRAIN_NONE;
    for (size_t i = 0; i < rig->inputNames.size(); ++i)
        if (rig->inputNames[i] == name)
            return uint32_t(i);
    return BRAIN_NONE;
}

uint32_t BRAIN_C_CALL
brain_rig_op_output_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->outputNames.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_op_output_name(const brain_rig *rig, uint32_t output)
{
    return rig && output < rig->outputNames.size() ? rig->outputNames[output].c_str()
                                                   : nullptr;
}

uint32_t BRAIN_C_CALL
brain_rig_find_op_output(const brain_rig *rig, const char *name)
{
    if (!rig || !name)
        return BRAIN_NONE;
    for (size_t i = 0; i < rig->outputNames.size(); ++i)
        if (rig->outputNames[i] == name)
            return uint32_t(i);
    return BRAIN_NONE;
}

uint64_t BRAIN_C_CALL
brain_rig_table_hash(const brain_rig *rig)
{
    return rig ? rig->tableHash : 0;
}

int BRAIN_C_CALL
brain_rig_check_program(const brain_rig *rig, const brain_program *program,
                        char **error)
{
    ClearError(error);
    if (!program) {
        SetErrorLiteral(error, "no program");
        return 0;
    }
    return brain_program_check_rig(program, rig ? rig->tableHash : 0,
                                   rig ? brain_rig_rigexec_format() : 0,
                                   rig ? brain_rig_registry_abi() : 0, error);
}

int BRAIN_C_CALL
brain_rig_make_host(brain_rig *rig, const brain_host *inner, brain_host *out)
{
    if (!rig || !out || out->struct_size < kFirstHostSize)
        return 0;
    rig->inner = CopyHost(inner);
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.ctx = rig;
    host.set_rig_input = &HostSetRigInput;
    host.reset_rig_input = &HostResetRigInput;
    host.commit_rig_inputs = &HostCommitRigInputs;
    host.query_sensor = &HostQuerySensor;
    host.emit_event = &HostEmitEvent;
    host.move_capsule = &HostMoveCapsule;
    host.drag_released = &HostDragReleased;
    host.move_capsule_output = &HostMoveCapsuleOutput;
    const size_t size = std::min<size_t>(out->struct_size, sizeof(brain_host));
    host.struct_size = uint32_t(size);
    std::memcpy(out, &host, size);
    return 1;
}

void BRAIN_C_CALL
brain_rig_set_time_moved(brain_rig *rig, int time_moved)
{
    if (rig)
        rig->rigHost->SetTimeMoved(time_moved != 0);
}

int BRAIN_C_CALL
brain_rig_set_input(brain_rig *rig, uint32_t input, uint8_t host_kind,
                    const void *value)
{
    try {
        return rig && rig->rigHost->SetRigInput(input, host_kind, value) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

int BRAIN_C_CALL
brain_rig_reset_input(brain_rig *rig, uint32_t input)
{
    try {
        return rig && rig->rigHost->ResetRigInput(input) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

void BRAIN_C_CALL
brain_rig_commit_inputs(brain_rig *rig)
{
    try {
        if (rig)
            rig->rigHost->CommitRigInputs();
    } catch (...) {
    }
}

uint32_t BRAIN_C_CALL
brain_rig_apply_pending_resets(brain_rig *rig, const brain_instance *brain)
{
    if (!rig || !brain)
        return 0;
    try {
        // brain_pending_rig_resets copies the queue from its start: up to
        // 64 inputs go through the stack, a longer queue through one heap
        // copy.
        uint32_t batch[64];
        const uint32_t count = brain_pending_rig_resets(brain, nullptr, 0);
        if (count == 0)
            return 0;
        if (count <= 64) {
            brain_pending_rig_resets(brain, batch, 64);
            for (uint32_t k = 0; k < count; ++k)
                rig->rigHost->ResetRigInput(batch[k]);
        } else {
            std::vector<uint32_t> all(count);
            brain_pending_rig_resets(brain, all.data(), count);
            for (uint32_t input : all)
                rig->rigHost->ResetRigInput(input);
        }
        rig->rigHost->CommitRigInputs();
        return count;
    } catch (...) {
        return 0;
    }
}

uint64_t BRAIN_C_CALL
brain_rig_failure_count(const brain_rig *rig)
{
    return rig ? uint64_t(rig->rigHost->GetFailureCount()) : 0;
}

uint64_t BRAIN_C_CALL
brain_rig_commit_count(const brain_rig *rig)
{
    return rig ? uint64_t(rig->rigHost->GetCommitCount()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_last_error(const brain_rig *rig)
{
    return rig ? rig->rigHost->GetLastError().c_str() : nullptr;
}

void BRAIN_C_CALL
brain_rig_clear_errors(brain_rig *rig)
{
    if (rig)
        rig->rigHost->ClearErrors();
}

int BRAIN_C_CALL
brain_rig_execute(brain_rig *rig, char **error)
{
    ClearError(error);
    if (!rig) {
        SetErrorLiteral(error, "no rig");
        return 0;
    }
    try {
        std::string why;
        rig->restCurrent = false;
        if (!rig->reader->Execute(&why)) {
            SetError(error, why.empty() ? std::string("the rig's evaluation failed")
                                        : "the rig's evaluation failed: " + why);
            return 0;
        }
        CopyJoints(*rig, rig->reader->GetJointPoseMatrices(), &rig->pose);
        return 1;
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

int BRAIN_C_CALL
brain_rig_is_valid(const brain_rig *rig)
{
    return rig && rig->reader->IsValid() ? 1 : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_windowed_operation_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->reader->GetWindowedOperationCount()) : 0;
}

void BRAIN_C_CALL
brain_rig_push_history(brain_rig *rig)
{
    try {
        if (rig && rig->reader->GetWindowedOperationCount() != 0)
            rig->reader->PushHistory();
    } catch (...) {
    }
}

uint32_t BRAIN_C_CALL
brain_rig_joint_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->jointPaths.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_joint_path(const brain_rig *rig, uint32_t joint)
{
    return rig && joint < rig->jointPaths.size() ? rig->jointPaths[joint].c_str()
                                                 : nullptr;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_parent(const brain_rig *rig, uint32_t joint)
{
    return rig && joint < rig->jointParents.size() ? rig->jointParents[joint]
                                                   : BRAIN_NONE;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_pose_matrices_f(const brain_rig *rig, float *out, uint32_t cap_joints)
{
    return rig ? WriteMatrices(rig->pose, rig->jointPaths.size(), out, cap_joints) : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_pose_matrices_d(const brain_rig *rig, double *out,
                                uint32_t cap_joints)
{
    return rig ? WriteMatrices(rig->pose, rig->jointPaths.size(), out, cap_joints) : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_rest_matrices_f(brain_rig *rig, float *out, uint32_t cap_joints)
{
    if (!rig)
        return 0;
    try {
        if (out && cap_joints)
            RefreshRest(*rig);
    } catch (...) {
        return 0;
    }
    return WriteMatrices(rig->rest, rig->jointPaths.size(), out, cap_joints);
}

uint32_t BRAIN_C_CALL
brain_rig_joint_rest_matrices_d(brain_rig *rig, double *out, uint32_t cap_joints)
{
    if (!rig)
        return 0;
    try {
        if (out && cap_joints)
            RefreshRest(*rig);
    } catch (...) {
        return 0;
    }
    return WriteMatrices(rig->rest, rig->jointPaths.size(), out, cap_joints);
}

int BRAIN_C_CALL
brain_rig_bind_taps(brain_rig *rig, const brain_program *program, char **error)
{
    ClearError(error);
    if (!rig || !program) {
        SetErrorLiteral(error, rig ? "no program" : "no rig");
        return 0;
    }
    try {
        std::string why;
        std::unique_ptr<brain::TapReader> taps =
            brain::TapReader::Create(*program->program, *rig->reader, &why);
        if (!taps) {
            SetError(error, why);
            return 0;
        }
        rig->tapCount = taps->GetTapCount();
        rig->taps = std::move(taps);
        return 1;
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

uint32_t BRAIN_C_CALL
brain_rig_tap_binding_count(const brain_rig *rig)
{
    return rig && rig->taps ? uint32_t(rig->tapCount) : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_feed_taps(brain_rig *rig, brain_instance *brain, uint32_t *refused)
{
    if (refused)
        *refused = 0;
    if (!rig || !rig->taps || !brain || !rig->reader->IsValid())
        return 0;
    struct Feed {
        brain_instance *brain;
        uint32_t refused;
    } feed{brain, 0};
    try {
        const size_t fed = rig->taps->ForEach(
            [](void *context, uint32_t tap, const brain::Value &value) {
                Feed *f = static_cast<Feed *>(context);
                const brain_value v = ToC(value);
                if (!brain_feed_tap(f->brain, tap, &v))
                    ++f->refused;
            },
            &feed);
        if (refused)
            *refused = feed.refused;
        return uint32_t(fed);
    } catch (...) {
        return 0;
    }
}

uint32_t BRAIN_C_CALL
brain_rig_read_taps(brain_rig *rig, uint32_t *taps, brain_value *values,
                    uint32_t cap)
{
    if (!rig || !rig->taps || !rig->reader->IsValid())
        return 0;
    struct Read {
        uint32_t *taps;
        brain_value *values;
        uint32_t cap;
        uint32_t count;
    } read{taps, values, cap, 0};
    try {
        rig->taps->ForEach(
            [](void *context, uint32_t tap, const brain::Value &value) {
                Read *r = static_cast<Read *>(context);
                if (r->count < r->cap) {
                    if (r->taps)
                        r->taps[r->count] = tap;
                    if (r->values)
                        r->values[r->count] = ToC(value);
                }
                ++r->count;
            },
            &read);
    } catch (...) {
        return 0;
    }
    return read.count;
}

brain_rig_driver *BRAIN_C_CALL
brain_rig_driver_create(brain_rig *rig, const brain_program *program,
                        const brain_host *engine, uint64_t seed, char **error)
{
    ClearError(error);
    if (!rig || !program) {
        SetErrorLiteral(error, rig ? "no program" : "no rig");
        return nullptr;
    }
    try {
        char *cError = nullptr;
        if (!brain_rig_check_program(rig, program, &cError)) {
            SetError(error, TakeError(cError, "the program does not fit the rig"));
            return nullptr;
        }
        if (!brain_rig_bind_taps(rig, program, &cError)) {
            SetError(error, "cannot bind the program's taps: " +
                                TakeError(cError, "unknown reason"));
            return nullptr;
        }
        if (engine && engine->struct_size < kFirstHostSize) {
            SetError(error, "the engine host's struct_size is " +
                                std::to_string(engine->struct_size) +
                                "; set it to sizeof(brain_host)");
            return nullptr;
        }
        auto driver = std::make_unique<brain_rig_driver>();
        driver->rig = rig;
        brain_host host;
        std::memset(&host, 0, sizeof(host));
        host.struct_size = sizeof(host);
        brain_rig_make_host(rig, engine, &host);
        driver->brain = brain_create(program, &host, seed, &cError);
        if (!driver->brain) {
            SetError(error, TakeError(cError, "brain_create failed"));
            return nullptr;
        }
        return driver.release();
    } catch (...) {
        SetCaught(error);
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_rig_driver_destroy(brain_rig_driver *driver)
{
    try {
        delete driver;
    } catch (...) {
    }
}

brain_instance *BRAIN_C_CALL
brain_rig_driver_brain(brain_rig_driver *driver)
{
    return driver ? driver->brain : nullptr;
}

namespace {

int
Evaluate(brain_rig_driver *driver, bool advance, char **error)
{
    driver->tapsFed = 0;
    if (!brain_rig_execute(driver->rig, error))
        return 0;
    if (advance)
        brain_rig_push_history(driver->rig);
    uint32_t refused = 0;
    const uint32_t fed = brain_rig_feed_taps(driver->rig, driver->brain, &refused);
    driver->tapsFed = fed - refused;
    return 1;
}

} // namespace

int BRAIN_C_CALL
brain_rig_driver_step(brain_rig_driver *driver, char **error)
{
    ClearError(error);
    if (!driver) {
        SetErrorLiteral(error, "no driver");
        return 0;
    }
    try {
        brain_tick(driver->brain);
        if (brain_is_failed(driver->brain)) {
            const char *reason = brain_last_error(driver->brain);
            SetError(error, std::string("the brain failed: ") + (reason ? reason : ""));
            return 0;
        }
        return Evaluate(driver, true, error);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

int BRAIN_C_CALL
brain_rig_driver_evaluate(brain_rig_driver *driver, char **error)
{
    ClearError(error);
    if (!driver) {
        SetErrorLiteral(error, "no driver");
        return 0;
    }
    try {
        return Evaluate(driver, false, error);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

uint32_t BRAIN_C_CALL
brain_rig_driver_taps_fed(const brain_rig_driver *driver)
{
    return driver ? driver->tapsFed : 0;
}

brain_rig_joint_angles *BRAIN_C_CALL
brain_rig_joint_angles_create(const brain_rig *rig, const brain_program *program,
                              uint32_t bridge, char **error)
{
    ClearError(error);
    if (!rig || !program) {
        SetErrorLiteral(error, rig ? "no program" : "no rig");
        return nullptr;
    }
    try {
        std::string why;
        auto out = std::make_unique<brain_rig_joint_angles>();
        out->reader =
            brain::JointAngleReader::Create(*program->program, bridge, *rig->reader, &why);
        if (!out->reader) {
            SetError(error, why);
            return nullptr;
        }
        out->angles.assign(out->reader->GetJointCount(), 0.0);
        return out.release();
    } catch (...) {
        SetCaught(error);
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_rig_joint_angles_destroy(brain_rig_joint_angles *angles)
{
    try {
        delete angles;
    } catch (...) {
    }
}

uint32_t BRAIN_C_CALL
brain_rig_joint_angles_count(const brain_rig_joint_angles *angles)
{
    return angles ? uint32_t(angles->reader->GetJointCount()) : 0;
}

int BRAIN_C_CALL
brain_rig_joint_angles_read(brain_rig_joint_angles *angles, brain_rig *rig,
                            const brain_instance *brain, double *out, uint32_t count)
{
    if (!angles || !rig || !out)
        return 0;
    try {
        if (!rig->reader->IsValid())
            return 0;
        RefreshRest(*rig);
        return angles->reader->ReadMatrices(
                   *rig->reader, rig->pose.data(), rig->rest.data(),
                   rig->jointPaths.size(), brain ? &LastRigWrite : nullptr,
                   const_cast<brain_instance *>(brain), out, count)
                   ? 1
                   : 0;
    } catch (...) {
        return 0;
    }
}

int BRAIN_C_CALL
brain_rig_joint_angles_publish(brain_rig_joint_angles *angles, brain_rig *rig,
                               const brain_instance *brain, brain_joint_loop *loop)
{
    if (!angles || !loop || !brain)
        return 0;
    const uint32_t count = uint32_t(angles->angles.size());
    if (!brain_rig_joint_angles_read(angles, rig, brain, angles->angles.data(), count))
        return 0;
    return brain_joint_loop_publish(loop, brain_tick_count(brain),
                                    angles->angles.data(), count);
}

} // extern "C"
