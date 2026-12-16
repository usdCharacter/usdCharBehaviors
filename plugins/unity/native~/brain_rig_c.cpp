#include "brain_rig_c.h"

#include "brainBinary/binary.h"
#include "brainBinary/program.h"
#include "brainBinary/value.h"
#include "brainRig/rigBinding.h"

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
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

static_assert(sizeof(brain_value) == 24, "brain_value is 24 bytes");
static_assert(std::is_same<rigExec::RigExecReal, float>::value ||
                  std::is_same<rigExec::RigExecReal, double>::value,
              "rigExec's real type is float or double");

const char kThrew[] = "an internal error occurred";

void
SetError(char **error, const std::string &text) noexcept
{
    if (!error)
        return;
    *error = nullptr;
    char *copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (!copy)
        return;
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

// The size of the first version of brain_host, which ended with
// move_capsule: brain_c refuses anything smaller.
constexpr size_t kFirstHostSize =
    offsetof(brain_host, move_capsule) + sizeof(brain_host::move_capsule);

// brain_host gained drag_released after its first version; this library
// forwards it when the brain_c.h it is compiled against has it.
template <class H, class = void> struct HasDragReleased : std::false_type {};
template <class H>
struct HasDragReleased<H, decltype((void)std::declval<H &>().drag_released)>
    : std::true_type {};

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

template <class Real>
void
CopyMatrix(const rigExec::RrMat4r &matrix, Real *out)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = Real(matrix._mtx[r][c]);
}

} // namespace

struct brain_rig {
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader;
    std::unique_ptr<brain::RigHost> rigHost;
    brain_host inner;
    bool hasInner = false;

    std::vector<std::string> inputNames;
    std::vector<uint8_t> inputKinds;
    std::vector<std::string> outputNames;
    uint64_t tableHash = 0;

    std::vector<std::string> jointPaths;
    std::vector<uint32_t> jointParents;
    std::vector<rigExec::RigExecReal> pose; // 16 per joint

    std::unique_ptr<brain::TapReader> taps;
    size_t tapCount = 0;

    std::string lastError;
};

namespace {

void
RefreshPose(brain_rig &rig)
{
    const std::vector<rigExec::RigExecRuntimeJointMatrix> joints =
        rig.reader->GetJointPoseMatrices();
    const size_t count = std::min(joints.size(), rig.jointPaths.size());
    for (size_t j = 0; j < count; ++j)
        CopyMatrix(joints[j].matrix, rig.pose.data() + j * 16);
}

// The forwarding host: rig writes to the reader, the rest to inner.
int BRAIN_C_CALL
HostSetRigInput(void *ctx, uint32_t input, uint8_t hostKind, const void *value)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    const bool ok = rig->rigHost->SetRigInput(input, hostKind, value);
    if (rig->hasInner && rig->inner.set_rig_input)
        rig->inner.set_rig_input(rig->inner.ctx, input, hostKind, value);
    return ok ? 1 : 0;
}

int BRAIN_C_CALL
HostResetRigInput(void *ctx, uint32_t input)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    const bool ok = rig->rigHost->ResetRigInput(input);
    if (rig->hasInner && rig->inner.reset_rig_input)
        rig->inner.reset_rig_input(rig->inner.ctx, input);
    return ok ? 1 : 0;
}

void BRAIN_C_CALL
HostCommitRigInputs(void *ctx)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    rig->rigHost->CommitRigInputs();
    if (rig->hasInner && rig->inner.commit_rig_inputs)
        rig->inner.commit_rig_inputs(rig->inner.ctx);
}

int BRAIN_C_CALL
HostQuerySensor(void *ctx, uint32_t sensor, brain_value *result,
                float *confidence)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    if (!rig->hasInner || !rig->inner.query_sensor)
        return 0;
    return rig->inner.query_sensor(rig->inner.ctx, sensor, result, confidence);
}

void BRAIN_C_CALL
HostEmitEvent(void *ctx, uint32_t event, uint8_t phase,
              const brain_value *payload, size_t payloadCount)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    if (rig->hasInner && rig->inner.emit_event)
        rig->inner.emit_event(rig->inner.ctx, event, phase, payload,
                              payloadCount);
}

void BRAIN_C_CALL
HostMoveCapsule(void *ctx, const float velocity[3], float dt)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    if (rig->hasInner && rig->inner.move_capsule)
        rig->inner.move_capsule(rig->inner.ctx, velocity, dt);
}

template <class H>
void BRAIN_C_CALL
HostDragReleased(void *ctx, uint32_t rigInput, const brain_value *value,
                 uint8_t commit)
{
    brain_rig *rig = static_cast<brain_rig *>(ctx);
    const H &inner = rig->inner;
    if (rig->hasInner && inner.drag_released)
        inner.drag_released(inner.ctx, rigInput, value, commit);
}

template <class H>
void
FillHost(H *host, brain_rig *rig, std::true_type)
{
    host->drag_released = &HostDragReleased<H>;
    (void)rig;
}

template <class H>
void
FillHost(H *, brain_rig *, std::false_type)
{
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
    return rigExec::RigExecFormatVersion;
}

uint32_t BRAIN_C_CALL
brain_rig_registry_abi(void)
{
    return rigExec::kRigExecRegistryAbiVersion;
}

brain_rig *BRAIN_C_CALL
brain_rig_open(const uint8_t *bytes, size_t size, char **error)
{
    ClearError(error);
    try {
        if (!bytes || size == 0) {
            SetError(error, "no .rigexec bytes were given");
            return nullptr;
        }
        std::string why;
        std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
            rigExec::RigExecRuntimeReader::Open(
                bytes, size, rigExec::RigExecBuiltinRegistrations(), &why);
        if (!reader) {
            SetError(error, why.empty() ? std::string("the .rigexec was refused")
                                        : why);
            return nullptr;
        }
        if (!reader->Execute(&why)) {
            SetError(error, "the rig's first evaluation failed: " + why);
            return nullptr;
        }
        std::unique_ptr<brain_rig> rig = std::make_unique<brain_rig>();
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
        rig->jointPaths.reserve(joints.size());
        for (const auto &joint : joints)
            rig->jointPaths.push_back(joint.path);
        rig->jointParents.assign(joints.size(), BRAIN_NONE);
        for (size_t j = 0; j < joints.size(); ++j) {
            size_t best = 0;
            const std::string &path = rig->jointPaths[j];
            for (size_t k = 0; k < joints.size(); ++k) {
                const std::string &other = rig->jointPaths[k];
                if (k == j || other.size() >= path.size() ||
                    other.size() <= best)
                    continue;
                if (path.compare(0, other.size(), other) == 0 &&
                    path[other.size()] == '/') {
                    best = other.size();
                    rig->jointParents[j] = uint32_t(k);
                }
            }
        }
        rig->pose.assign(joints.size() * 16, rigExec::RigExecReal(0));
        for (size_t j = 0; j < joints.size(); ++j)
            CopyMatrix(joints[j].matrix, rig->pose.data() + j * 16);
        return rig.release();
    } catch (const std::bad_alloc &) {
        SetErrorLiteral(error, "out of memory");
    } catch (const std::exception &e) {
        SetError(error, e.what());
    } catch (...) {
        SetErrorLiteral(error, kThrew);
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
    if (!rig || input >= rig->inputNames.size())
        return nullptr;
    return rig->inputNames[input].c_str();
}

uint8_t BRAIN_C_CALL
brain_rig_host_input_kind(const brain_rig *rig, uint32_t input)
{
    if (!rig || input >= rig->inputKinds.size())
        return 0xff;
    return rig->inputKinds[input];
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
    if (!rig || output >= rig->outputNames.size())
        return nullptr;
    return rig->outputNames[output].c_str();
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
    if (!rig) {
        SetErrorLiteral(error, "no rig");
        return 0;
    }
    if (!program) {
        SetErrorLiteral(error, "no program");
        return 0;
    }
    return brain_program_check_rig(program, rig->tableHash,
                                   rigExec::RigExecFormatVersion,
                                   rigExec::kRigExecRegistryAbiVersion, error);
}

int BRAIN_C_CALL
brain_rig_make_host(brain_rig *rig, const brain_host *inner, brain_host *out)
{
    if (!rig || !out || out->struct_size < kFirstHostSize)
        return 0;
    std::memset(&rig->inner, 0, sizeof(rig->inner));
    rig->hasInner = false;
    if (inner && inner->struct_size >= sizeof(uint32_t)) {
        const size_t size = std::min<size_t>(inner->struct_size, sizeof(brain_host));
        std::memcpy(&rig->inner, inner, size);
        rig->inner.struct_size = uint32_t(size);
        rig->hasInner = true;
    }
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.ctx = rig;
    host.set_rig_input = &HostSetRigInput;
    host.reset_rig_input = &HostResetRigInput;
    host.commit_rig_inputs = &HostCommitRigInputs;
    host.query_sensor = &HostQuerySensor;
    host.emit_event = &HostEmitEvent;
    host.move_capsule = &HostMoveCapsule;
    FillHost(&host, rig, HasDragReleased<brain_host>());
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
    if (!rig)
        return 0;
    try {
        return rig->rigHost->SetRigInput(input, host_kind, value) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

int BRAIN_C_CALL
brain_rig_reset_input(brain_rig *rig, uint32_t input)
{
    if (!rig)
        return 0;
    try {
        return rig->rigHost->ResetRigInput(input) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

void BRAIN_C_CALL
brain_rig_commit_inputs(brain_rig *rig)
{
    if (!rig)
        return;
    try {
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
        const uint32_t count = brain_pending_rig_resets(brain, nullptr, 0);
        if (count == 0)
            return 0;
        std::vector<uint32_t> inputs(count);
        const uint32_t got = brain_pending_rig_resets(brain, inputs.data(), count);
        const uint32_t n = std::min(got, count);
        for (uint32_t k = 0; k < n; ++k)
            rig->rigHost->ResetRigInput(inputs[k]);
        rig->rigHost->CommitRigInputs();
        return n;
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
    if (!rig)
        return nullptr;
    return rig->rigHost->GetLastError().c_str();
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
        if (!rig->reader->Execute(&why)) {
            SetError(error, why.empty() ? std::string("the evaluation failed") : why);
            return 0;
        }
        RefreshPose(*rig);
        return 1;
    } catch (const std::bad_alloc &) {
        SetErrorLiteral(error, "out of memory");
    } catch (const std::exception &e) {
        SetError(error, e.what());
    } catch (...) {
        SetErrorLiteral(error, kThrew);
    }
    return 0;
}

int BRAIN_C_CALL
brain_rig_is_valid(const brain_rig *rig)
{
    return rig && rig->reader->IsValid() ? 1 : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->jointPaths.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_joint_path(const brain_rig *rig, uint32_t joint)
{
    if (!rig || joint >= rig->jointPaths.size())
        return nullptr;
    return rig->jointPaths[joint].c_str();
}

uint32_t BRAIN_C_CALL
brain_rig_joint_parent(const brain_rig *rig, uint32_t joint)
{
    if (!rig || joint >= rig->jointParents.size())
        return BRAIN_NONE;
    return rig->jointParents[joint];
}

uint32_t BRAIN_C_CALL
brain_rig_joint_pose_matrices_f(const brain_rig *rig, float *out,
                                uint32_t cap_joints)
{
    if (!rig)
        return 0;
    const uint32_t count = uint32_t(rig->jointPaths.size());
    if (out) {
        const size_t n = size_t(std::min(count, cap_joints)) * 16;
        for (size_t k = 0; k < n; ++k)
            out[k] = float(rig->pose[k]);
    }
    return count;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_pose_matrices_d(const brain_rig *rig, double *out,
                                uint32_t cap_joints)
{
    if (!rig)
        return 0;
    const uint32_t count = uint32_t(rig->jointPaths.size());
    if (out) {
        const size_t n = size_t(std::min(count, cap_joints)) * 16;
        for (size_t k = 0; k < n; ++k)
            out[k] = double(rig->pose[k]);
    }
    return count;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_rest_matrices_f(const brain_rig *rig, float *out,
                                uint32_t cap_joints)
{
    if (!rig)
        return 0;
    const uint32_t count = uint32_t(rig->jointPaths.size());
    if (!out)
        return count;
    try {
        const std::vector<rigExec::RigExecRuntimeJointMatrix> rest =
            rig->reader->GetJointRestMatrices();
        const size_t n = std::min<size_t>(std::min(count, cap_joints), rest.size());
        for (size_t j = 0; j < n; ++j)
            CopyMatrix(rest[j].matrix, out + j * 16);
    } catch (...) {
    }
    return count;
}

int BRAIN_C_CALL
brain_rig_bind_taps(brain_rig *rig, const uint8_t *brainexec, size_t size,
                    char **error)
{
    ClearError(error);
    if (!rig) {
        SetErrorLiteral(error, "no rig");
        return 0;
    }
    if (!brainexec || size == 0) {
        SetErrorLiteral(error, "no .brainexec bytes were given");
        return 0;
    }
    try {
        brain::Program program;
        std::string why;
        if (!brain::ReadProgram(brainexec, size, &program, &why)) {
            SetError(error, why);
            return 0;
        }
        std::unique_ptr<brain::TapReader> taps =
            brain::TapReader::Create(program, *rig->reader, &why);
        if (!taps) {
            SetError(error, why);
            return 0;
        }
        rig->tapCount = taps->GetTapCount();
        rig->taps = std::move(taps);
        return 1;
    } catch (const std::bad_alloc &) {
        SetErrorLiteral(error, "out of memory");
    } catch (const std::exception &e) {
        SetError(error, e.what());
    } catch (...) {
        SetErrorLiteral(error, kThrew);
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

} // extern "C"
