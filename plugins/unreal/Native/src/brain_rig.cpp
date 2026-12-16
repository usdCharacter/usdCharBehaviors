// brain_rig: the C shim over rigExecRuntime and brainRig (brain_rig.h).
// Compiled with the host toolchain into the same shared library as
// brain_c_static, so the engine plugin that loads it sees C only.

#include "brain_rig.h"

#include "brainBinary/binary.h"
#include "brainBinary/program.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <string>
#include <vector>

struct brain_rig {
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader;
    std::vector<std::string> inputNames;
    std::vector<uint8_t> inputKinds;
    std::vector<std::string> opOutputNames;
    std::vector<std::string> jointPaths;
    std::vector<uint32_t> jointParents;
    uint64_t tableHash = 0;
    int drivers = 0;
};

namespace {

/// One element of each host kind the brain sends, widened to double.
struct LastInput {
    bool set = false;
    uint8_t kind = 0;
    double values[16] = {};
};

/// Sizes in elements of the host kinds the brain sends (0: not sent).
uint32_t
HostKindElements(uint8_t kind)
{
    switch (kind) {
    case 0: // double
    case 1: // float
    case 2: // bool
    case 3: // int
        return 1;
    case 4: // matrix4d
        return 16;
    case 6: // vec3d
    case 7: // vec3f
        return 3;
    default:
        return 0;
    }
}

void
Widen(uint8_t kind, const void *data, double out[16])
{
    std::memset(out, 0, 16 * sizeof(double));
    switch (kind) {
    case 0:
    case 4:
    case 6:
        std::memcpy(out, data, HostKindElements(kind) * sizeof(double));
        break;
    case 1:
    case 7: {
        float values[3] = {0, 0, 0};
        std::memcpy(values, data, HostKindElements(kind) * sizeof(float));
        for (uint32_t i = 0; i < HostKindElements(kind); ++i)
            out[i] = double(values[i]);
        break;
    }
    case 2: {
        uint8_t value = 0;
        std::memcpy(&value, data, 1);
        out[0] = value ? 1.0 : 0.0;
        break;
    }
    case 3: {
        int32_t value = 0;
        std::memcpy(&value, data, sizeof(value));
        out[0] = double(value);
        break;
    }
    default:
        break;
    }
}

char *
CopyString(const std::string &text)
{
    // Freed by brain_free_string, which is free() in brain_c.
    char *copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (copy)
        std::memcpy(copy, text.c_str(), text.size() + 1);
    return copy;
}

void
SetError(char **error, const std::string &text)
{
    if (error)
        *error = CopyString(text);
}

void
ClearError(char **error)
{
    if (error)
        *error = nullptr;
}

/// Takes ownership of a brain_c error string and returns its text.
std::string
TakeError(char *error, const char *fallback)
{
    std::string text = error ? error : fallback;
    brain_free_string(error);
    return text;
}

void
CopyMatrix(const rigExec::RigExecRuntimeJointMatrix &joint, double *out)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = double(joint.matrix._mtx[r][c]);
}

/// The nearest joint whose path is a proper ancestor of each joint's path.
std::vector<uint32_t>
JointParents(const std::vector<std::string> &paths)
{
    std::vector<uint32_t> parents(paths.size(), BRAIN_NONE);
    for (size_t j = 0; j < paths.size(); ++j) {
        size_t best = 0;
        for (size_t k = 0; k < paths.size(); ++k) {
            const std::string &candidate = paths[k];
            if (k == j || candidate.size() >= paths[j].size() ||
                candidate.size() <= best)
                continue;
            const bool prefix =
                paths[j].compare(0, candidate.size(), candidate) == 0 &&
                (paths[j][candidate.size()] == '/' || candidate == "/");
            if (prefix) {
                best = candidate.size();
                parents[j] = uint32_t(k);
            }
        }
    }
    return parents;
}

} // namespace

struct brain_rig_driver {
    brain_rig *rig = nullptr;
    brain_program *program = nullptr;
    brain_instance *brain = nullptr;
    brain::Program cppProgram;
    std::unique_ptr<brain::RigHost> rigHost;
    std::unique_ptr<brain::TapReader> taps;
    brain_host engine;
    std::vector<LastInput> lastInputs;
    uint32_t tapsFed = 0;
    uint32_t failures = 0;
    std::string lastRigError;

    ~brain_rig_driver()
    {
        brain_destroy(brain);
        brain_program_free(program);
    }

    bool Evaluate(std::string *error)
    {
        if (!rig->reader->Execute(error))
            return false;
        tapsFed = 0;
        taps->Visit([this](uint32_t tap, const brain::Value &value) {
            brain_value v;
            std::memset(&v, 0, sizeof(v));
            v.type = uint8_t(value.type);
            v.i = value.i;
            std::memcpy(v.f, value.f, sizeof(v.f));
            if (brain_feed_tap(brain, tap, &v))
                ++tapsFed;
        });
        return true;
    }

    void NoteRigFailure()
    {
        if (rigHost->GetFailureCount() != failures) {
            failures = uint32_t(rigHost->GetFailureCount());
            lastRigError = rigHost->GetLastError();
        }
    }

    static int BRAIN_C_CALL SetRigInput(void *ctx, uint32_t input,
                                        uint8_t hostKind, const void *value)
    {
        brain_rig_driver *self = static_cast<brain_rig_driver *>(ctx);
        const bool ok = self->rigHost->SetRigInput(input, hostKind, value);
        if (ok && input < self->lastInputs.size() && value &&
            HostKindElements(hostKind)) {
            LastInput &last = self->lastInputs[input];
            last.set = true;
            last.kind = hostKind;
            Widen(hostKind, value, last.values);
        }
        self->NoteRigFailure();
        return ok ? 1 : 0;
    }

    static int BRAIN_C_CALL ResetRigInput(void *ctx, uint32_t input)
    {
        brain_rig_driver *self = static_cast<brain_rig_driver *>(ctx);
        const bool ok = self->rigHost->ResetRigInput(input);
        if (input < self->lastInputs.size())
            self->lastInputs[input].set = false;
        self->NoteRigFailure();
        return ok ? 1 : 0;
    }

    static void BRAIN_C_CALL CommitRigInputs(void *ctx)
    {
        static_cast<brain_rig_driver *>(ctx)->rigHost->CommitRigInputs();
    }

    static int BRAIN_C_CALL QuerySensor(void *ctx, uint32_t sensor,
                                        brain_value *result, float *confidence)
    {
        const brain_host &engine = static_cast<brain_rig_driver *>(ctx)->engine;
        return engine.query_sensor
                   ? engine.query_sensor(engine.ctx, sensor, result, confidence)
                   : 0;
    }

    static void BRAIN_C_CALL EmitEvent(void *ctx, uint32_t event, uint8_t phase,
                                       const brain_value *payload,
                                       size_t payloadCount)
    {
        const brain_host &engine = static_cast<brain_rig_driver *>(ctx)->engine;
        if (engine.emit_event)
            engine.emit_event(engine.ctx, event, phase, payload, payloadCount);
    }

    static void BRAIN_C_CALL MoveCapsule(void *ctx, const float velocity[3],
                                         float dt)
    {
        const brain_host &engine = static_cast<brain_rig_driver *>(ctx)->engine;
        if (engine.move_capsule)
            engine.move_capsule(engine.ctx, velocity, dt);
    }
};

extern "C" {

uint32_t BRAIN_C_CALL
brain_rig_api_version(void)
{
    return BRAIN_RIG_API_VERSION;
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
    if (!bytes || size == 0) {
        SetError(error, "brain_rig_open: no bytes");
        return nullptr;
    }
    try {
        std::string reason;
        std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
            rigExec::RigExecRuntimeReader::Open(
                bytes, size, rigExec::RigExecBuiltinRegistrations(), &reason);
        if (!reader) {
            SetError(error, "cannot open the .rigexec: " + reason);
            return nullptr;
        }
        std::unique_ptr<brain_rig> rig = std::make_unique<brain_rig>();
        rig->reader = std::move(reader);
        const size_t inputCount = rig->reader->GetHostInputCount();
        for (size_t i = 0; i < inputCount; ++i) {
            const rigExec::RigExecHostInputInfo &info =
                rig->reader->GetHostInputInfo(i);
            rig->inputNames.push_back(info.name);
            rig->inputKinds.push_back(uint8_t(info.kind));
        }
        const size_t outputCount = rig->reader->GetOpOutputCount();
        for (size_t i = 0; i < outputCount; ++i) {
            rigExec::RigExecRuntimeOpOutput output;
            rig->reader->GetOpOutput(i, &output);
            rig->opOutputNames.push_back(output.name);
        }
        const brain::RigTable table = brain::MakeRigTable(*rig->reader);
        rig->tableHash = brain::HashRigTable(table);
        if (!rig->reader->Execute(&reason)) {
            SetError(error, "the rig's first Execute failed: " + reason);
            return nullptr;
        }
        for (const rigExec::RigExecRuntimeJointMatrix &joint :
             rig->reader->GetJointPoseMatrices())
            rig->jointPaths.push_back(joint.path);
        rig->jointParents = JointParents(rig->jointPaths);
        return rig.release();
    } catch (const std::exception &e) {
        SetError(error, std::string("brain_rig_open: ") + e.what());
    } catch (...) {
        SetError(error, "brain_rig_open: unknown exception");
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_rig_free(brain_rig *rig)
{
    delete rig;
}

uint32_t BRAIN_C_CALL
brain_rig_host_input_count(const brain_rig *rig)
{
    return rig ? uint32_t(rig->inputNames.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_host_input_name(const brain_rig *rig, uint32_t input)
{
    return rig && input < rig->inputNames.size()
               ? rig->inputNames[input].c_str()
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
    return rig ? uint32_t(rig->opOutputNames.size()) : 0;
}

const char *BRAIN_C_CALL
brain_rig_op_output_name(const brain_rig *rig, uint32_t output)
{
    return rig && output < rig->opOutputNames.size()
               ? rig->opOutputNames[output].c_str()
               : nullptr;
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
        SetError(error, "brain_rig_check_program: no program");
        return 0;
    }
    return brain_program_check_rig(program, rig ? rig->tableHash : 0,
                                   rig ? brain_rig_rigexec_format() : 0,
                                   rig ? brain_rig_registry_abi() : 0, error);
}

int BRAIN_C_CALL
brain_rig_execute(brain_rig *rig, char **error)
{
    ClearError(error);
    if (!rig) {
        SetError(error, "brain_rig_execute: no rig");
        return 0;
    }
    try {
        std::string reason;
        if (rig->reader->Execute(&reason))
            return 1;
        SetError(error, "rig Execute failed: " + reason);
    } catch (const std::exception &e) {
        SetError(error, std::string("rig Execute threw: ") + e.what());
    } catch (...) {
        SetError(error, "rig Execute threw");
    }
    return 0;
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

static uint32_t
CopyJoints(const std::vector<rigExec::RigExecRuntimeJointMatrix> &joints,
           const brain_rig *rig, double *out, uint32_t cap)
{
    // The reader lists joints in path order; match by path so the indices
    // are the handle's even if a later Execute listed fewer.
    const uint32_t count = uint32_t(rig->jointPaths.size());
    if (!out || cap == 0)
        return count;
    for (uint32_t j = 0; j < count && j < cap; ++j) {
        double *m = out + size_t(j) * 16;
        if (j < joints.size() && joints[j].path == rig->jointPaths[j]) {
            CopyMatrix(joints[j], m);
            continue;
        }
        bool found = false;
        for (const rigExec::RigExecRuntimeJointMatrix &joint : joints)
            if (joint.path == rig->jointPaths[j]) {
                CopyMatrix(joint, m);
                found = true;
                break;
            }
        if (!found) {
            std::memset(m, 0, 16 * sizeof(double));
            m[0] = m[5] = m[10] = m[15] = 1.0;
        }
    }
    return count;
}

uint32_t BRAIN_C_CALL
brain_rig_joint_pose_matrices(const brain_rig *rig, double *out, uint32_t cap)
{
    if (!rig)
        return 0;
    try {
        return CopyJoints(rig->reader->GetJointPoseMatrices(), rig, out, cap);
    } catch (...) {
        return 0;
    }
}

uint32_t BRAIN_C_CALL
brain_rig_joint_rest_matrices(const brain_rig *rig, double *out, uint32_t cap)
{
    if (!rig)
        return 0;
    try {
        return CopyJoints(rig->reader->GetJointRestMatrices(), rig, out, cap);
    } catch (...) {
        return 0;
    }
}

brain_rig_driver *BRAIN_C_CALL
brain_rig_driver_create(brain_rig *rig, const uint8_t *brainexec, size_t size,
                        const brain_host *engine, uint64_t seed,
                        int use_program_seed, char **error)
{
    ClearError(error);
    if (!rig || !brainexec || size == 0) {
        SetError(error, "brain_rig_driver_create: no rig or no program bytes");
        return nullptr;
    }
    try {
        std::unique_ptr<brain_rig_driver> driver = std::make_unique<brain_rig_driver>();
        driver->rig = rig;
        std::memset(&driver->engine, 0, sizeof(driver->engine));
        if (engine) {
            if (engine->struct_size == 0) {
                SetError(error, "brain_rig_driver_create: the engine host's "
                                "struct_size is 0");
                return nullptr;
            }
            const size_t bytes = engine->struct_size < sizeof(brain_host)
                                     ? engine->struct_size
                                     : sizeof(brain_host);
            std::memcpy(&driver->engine, engine, bytes);
        }

        char *cError = nullptr;
        driver->program = brain_load(brainexec, size, &cError);
        if (!driver->program) {
            SetError(error, TakeError(cError, "the .brainexec was refused"));
            return nullptr;
        }
        if (!brain_rig_check_program(rig, driver->program, &cError)) {
            SetError(error, TakeError(cError, "the program does not fit the rig"));
            return nullptr;
        }

        // brainRig's TapReader binds against the C++ program; the bytes
        // are the same ones brain_load accepted.
        std::string reason;
        if (!brain::ReadProgram(brainexec, size, &driver->cppProgram, &reason)) {
            SetError(error, "cannot read the program for its taps: " + reason);
            return nullptr;
        }
        driver->taps =
            brain::TapReader::Create(driver->cppProgram, *rig->reader, &reason);
        if (!driver->taps) {
            SetError(error, "cannot bind the program's taps: " + reason);
            return nullptr;
        }
        driver->rigHost = std::make_unique<brain::RigHost>(rig->reader.get());
        driver->lastInputs.assign(rig->inputNames.size(), LastInput());

        brain_host host;
        std::memset(&host, 0, sizeof(host));
        host.struct_size = sizeof(host);
        host.ctx = driver.get();
        host.set_rig_input = &brain_rig_driver::SetRigInput;
        host.reset_rig_input = &brain_rig_driver::ResetRigInput;
        host.commit_rig_inputs = &brain_rig_driver::CommitRigInputs;
        host.query_sensor = &brain_rig_driver::QuerySensor;
        host.emit_event = &brain_rig_driver::EmitEvent;
        host.move_capsule = &brain_rig_driver::MoveCapsule;
        const uint64_t useSeed =
            use_program_seed ? brain_program_seed(driver->program) : seed;
        driver->brain = brain_create(driver->program, &host, useSeed, &cError);
        if (!driver->brain) {
            SetError(error, TakeError(cError, "brain_create failed"));
            return nullptr;
        }
        ++rig->drivers;
        return driver.release();
    } catch (const std::exception &e) {
        SetError(error, std::string("brain_rig_driver_create: ") + e.what());
    } catch (...) {
        SetError(error, "brain_rig_driver_create: unknown exception");
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_rig_driver_free(brain_rig_driver *driver)
{
    if (!driver)
        return;
    --driver->rig->drivers;
    delete driver;
}

brain_instance *BRAIN_C_CALL
brain_rig_driver_brain(brain_rig_driver *driver)
{
    return driver ? driver->brain : nullptr;
}

const brain_program *BRAIN_C_CALL
brain_rig_driver_program(const brain_rig_driver *driver)
{
    return driver ? driver->program : nullptr;
}

int BRAIN_C_CALL
brain_rig_driver_step(brain_rig_driver *driver, char **error)
{
    ClearError(error);
    if (!driver) {
        SetError(error, "brain_rig_driver_step: no driver");
        return 0;
    }
    brain_tick(driver->brain);
    if (brain_is_failed(driver->brain)) {
        const char *reason = brain_last_error(driver->brain);
        SetError(error, std::string("the brain failed: ") + (reason ? reason : ""));
        return 0;
    }
    try {
        std::string reason;
        if (!driver->Evaluate(&reason)) {
            SetError(error, "rig Execute failed: " + reason);
            return 0;
        }
        return 1;
    } catch (const std::exception &e) {
        SetError(error, std::string("brain_rig_driver_step: ") + e.what());
    } catch (...) {
        SetError(error, "brain_rig_driver_step: unknown exception");
    }
    return 0;
}

int BRAIN_C_CALL
brain_rig_driver_evaluate(brain_rig_driver *driver, char **error)
{
    ClearError(error);
    if (!driver) {
        SetError(error, "brain_rig_driver_evaluate: no driver");
        return 0;
    }
    try {
        std::string reason;
        if (driver->Evaluate(&reason))
            return 1;
        SetError(error, "rig Execute failed: " + reason);
    } catch (const std::exception &e) {
        SetError(error, std::string("brain_rig_driver_evaluate: ") + e.what());
    } catch (...) {
        SetError(error, "brain_rig_driver_evaluate: unknown exception");
    }
    return 0;
}

uint32_t BRAIN_C_CALL
brain_rig_driver_taps_fed(const brain_rig_driver *driver)
{
    return driver ? driver->tapsFed : 0;
}

uint32_t BRAIN_C_CALL
brain_rig_driver_apply_pending_resets(brain_rig_driver *driver)
{
    if (!driver)
        return 0;
    const uint32_t count = brain_pending_rig_resets(driver->brain, nullptr, 0);
    if (count == 0)
        return 0;
    try {
        std::vector<uint32_t> inputs(count);
        brain_pending_rig_resets(driver->brain, inputs.data(), count);
        for (uint32_t input : inputs)
            brain_rig_driver::ResetRigInput(driver, input);
        driver->rigHost->CommitRigInputs();
    } catch (...) {
        return 0;
    }
    return count;
}

int BRAIN_C_CALL
brain_rig_driver_last_input(const brain_rig_driver *driver, uint32_t input,
                            uint8_t *kind, double out[16])
{
    if (!driver || !kind || !out || input >= driver->lastInputs.size() ||
        !driver->lastInputs[input].set)
        return 0;
    *kind = driver->lastInputs[input].kind;
    std::memcpy(out, driver->lastInputs[input].values, 16 * sizeof(double));
    return 1;
}

uint32_t BRAIN_C_CALL
brain_rig_driver_rig_write_failures(const brain_rig_driver *driver)
{
    return driver ? driver->failures : 0;
}

const char *BRAIN_C_CALL
brain_rig_driver_last_rig_error(const brain_rig_driver *driver)
{
    return driver ? driver->lastRigError.c_str() : nullptr;
}

} // extern "C"
