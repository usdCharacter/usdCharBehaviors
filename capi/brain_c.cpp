#include "brain_c.h"
#include "brain_c_internal.h"

#include "brainBinary/binary.h"
#include "brainBinary/program.h"
#include "brainBinary/value.h"
#include "brainRobot/jointLoop.h"
#include "brainRuntime/runtime.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

/// brain_c: the C API over brainRuntime. Every entry point tolerates null
/// handles and pointers and out-of-range indices, and no C++ exception
/// leaves it: a body that throws returns the function's failure value,
/// and a brain_tick that throws marks its instance failed.

static_assert(int(BRAIN_BOOL) == int(brain::ValueType::Bool), "value types");
static_assert(int(BRAIN_INT) == int(brain::ValueType::Int), "value types");
static_assert(int(BRAIN_FLOAT) == int(brain::ValueType::Float), "value types");
static_assert(int(BRAIN_FLOAT2) == int(brain::ValueType::Float2), "value types");
static_assert(int(BRAIN_FLOAT3) == int(brain::ValueType::Float3), "value types");
static_assert(int(BRAIN_QUATF) == int(brain::ValueType::Quatf), "value types");
static_assert(int(BRAIN_EVENT) == int(brain::ValueType::Event), "value types");
static_assert(brain::kValueTypeCount == 7, "brain_value_type lists every type");
static_assert(BRAIN_NONE == brain::kNone, "BRAIN_NONE is brain::kNone");
static_assert(int(BRAIN_OUTPUT_RIG_BINDING) == int(brain::OutputKind::RigBinding),
              "output kinds");
static_assert(int(BRAIN_OUTPUT_LAYER_DRIVE) == int(brain::OutputKind::LayerDrive),
              "output kinds");
static_assert(int(BRAIN_OUTPUT_EVENT) == int(brain::OutputKind::Event),
              "output kinds");
static_assert(int(BRAIN_OUTPUT_LOCOMOTION) == int(brain::OutputKind::Locomotion),
              "output kinds");
static_assert(int(BRAIN_PHASE_FIRE) == int(brain::EventPhase::Fire), "phases");
static_assert(int(BRAIN_PHASE_OPEN) == int(brain::EventPhase::Open), "phases");
static_assert(int(BRAIN_PHASE_CLOSE) == int(brain::EventPhase::Close), "phases");
static_assert(int(BRAIN_COMMIT_NONE) == int(brain::ManipCommit::None), "commits");
static_assert(int(BRAIN_COMMIT_ANIMATION) == int(brain::ManipCommit::Animation),
              "commits");
static_assert(int(BRAIN_COMMIT_DEFAULT) == int(brain::ManipCommit::Default),
              "commits");
static_assert(int(BRAIN_COMMIT_LAYER) == int(brain::ManipCommit::Layer), "commits");
static_assert(int(BRAIN_JOINT_POSITION) == int(brain::JointMode::Position) &&
                  int(BRAIN_JOINT_HOLD) == int(brain::JointMode::Hold) &&
                  int(BRAIN_JOINT_DAMP) == int(brain::JointMode::Damp) &&
                  int(BRAIN_JOINT_ZERO_TORQUE) == int(brain::JointMode::ZeroTorque),
              "joint modes");
static_assert(sizeof(brain::JointMode) == sizeof(uint8_t), "joint modes are bytes");
static_assert(int(BRAIN_TRIP_NONE) == int(brain::TripReason::None) &&
                  int(BRAIN_TRIP_ESTOP) == int(brain::TripReason::EStop) &&
                  int(BRAIN_TRIP_WATCHDOG) == int(brain::TripReason::Watchdog) &&
                  int(BRAIN_TRIP_TORQUE) == int(brain::TripReason::Torque) &&
                  int(BRAIN_TRIP_BAD_INPUT) == int(brain::TripReason::BadInput) &&
                  int(BRAIN_TRIP_DYNAMICS) == int(brain::TripReason::Dynamics),
              "trip reasons");
static_assert(int(BRAIN_JOINT_FROM_POSE_MATRIX) == int(brain::JointSource::PoseMatrix) &&
                  int(BRAIN_JOINT_FROM_OP_OUTPUT) == int(brain::JointSource::OpOutput) &&
                  int(BRAIN_JOINT_FROM_RIG_INPUT) == int(brain::JointSource::RigInput),
              "joint sources");
static_assert(int(BRAIN_SEMANTIC_CUSTOM) == int(brain::ChannelSemantic::Custom) &&
                  int(BRAIN_SEMANTIC_MOVE) == int(brain::ChannelSemantic::Move) &&
                  int(BRAIN_SEMANTIC_LOOK) == int(brain::ChannelSemantic::Look) &&
                  int(BRAIN_SEMANTIC_ACTION) == int(brain::ChannelSemantic::Action),
              "channel semantics");
static_assert(int(BRAIN_SOURCE_PLAYER) == int(brain::SourceKind::Player) &&
                  int(BRAIN_SOURCE_AI) == int(brain::SourceKind::Ai) &&
                  int(BRAIN_SOURCE_TIMELINE) == int(brain::SourceKind::Timeline) &&
                  int(BRAIN_SOURCE_NETWORK) == int(brain::SourceKind::Network) &&
                  int(BRAIN_SOURCE_SCRIPT) == int(brain::SourceKind::Script),
              "source kinds");
static_assert(int(BRAIN_REDUCE_LATEST) == int(brain::TapReduce::Latest) &&
                  int(BRAIN_REDUCE_ANY) == int(brain::TapReduce::Any) &&
                  int(BRAIN_REDUCE_ALL) == int(brain::TapReduce::All) &&
                  int(BRAIN_REDUCE_MIN) == int(brain::TapReduce::Min) &&
                  int(BRAIN_REDUCE_MAX) == int(brain::TapReduce::Max),
              "tap reduce rules");
static_assert(int(BRAIN_LOCOMOTION_ROOT_MOTION) == int(brain::LocomotionMode::RootMotion) &&
                  int(BRAIN_LOCOMOTION_CAPSULE) == int(brain::LocomotionMode::Capsule) &&
                  int(BRAIN_LOCOMOTION_PROCEDURAL) == int(brain::LocomotionMode::Procedural) &&
                  int(BRAIN_LOCOMOTION_LEARNED) == int(brain::LocomotionMode::Learned),
              "locomotion modes");
static_assert(int(BRAIN_UP_AXIS_Y) == int(brain::UpAxis::Y) &&
                  int(BRAIN_UP_AXIS_Z) == int(brain::UpAxis::Z),
              "up axes");
static_assert(int(BRAIN_EVENT_INPUT) == int(brain::InputEvent::Kind::Input) &&
                  int(BRAIN_EVENT_DRAG) == int(brain::InputEvent::Kind::Drag) &&
                  int(BRAIN_EVENT_TAP) == int(brain::InputEvent::Kind::Tap) &&
                  int(BRAIN_EVENT_SENSOR_ANSWER) ==
                      int(brain::InputEvent::Kind::SensorAnswer) &&
                  int(BRAIN_EVENT_SOURCE_ENABLED) ==
                      int(brain::InputEvent::Kind::SourceEnabled) &&
                  int(BRAIN_EVENT_HELD) == int(brain::InputEvent::Kind::Held),
              "input event kinds");
static_assert(offsetof(brain_host, struct_size) == 0,
              "struct_size is the first member of brain_host");

struct brain_joint_loop {
    std::unique_ptr<brain::JointLoop> loop;
};

namespace {

/// A brain_value as a canonical Value: unused components zero, a bool or
/// event stored as 0 or 1. False for a null pointer or an unknown type.
bool
ToValue(const brain_value *in, brain::Value *out)
{
    if (!in || in->type >= brain::kValueTypeCount)
        return false;
    brain::Value v;
    v.type = brain::ValueType(in->type);
    const int floats = brain::ValueTypeFloatCount(v.type);
    if (floats) {
        for (int k = 0; k < floats; ++k)
            v.f[k] = in->f[k];
    } else if (v.type == brain::ValueType::Int) {
        v.i = in->i;
    } else {
        v.i = in->i != 0;
    }
    *out = v;
    return true;
}

/// Every byte of \p out is written, padding included, so a host may
/// compare brain_values with memcmp.
void
FromValue(const brain::Value &in, brain_value *out)
{
    std::memset(out, 0, sizeof(*out));
    out->type = uint8_t(in.type);
    out->i = in.i;
    for (int k = 0; k < 4; ++k)
        out->f[k] = in.f[k];
}

/// A malloc'd copy of \p text in *error, for brain_free_string. A copy
/// that cannot be allocated leaves *error null.
void
SetError(char **error, const std::string &text)
{
    if (!error)
        return;
    char *copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (copy)
        std::memcpy(copy, text.c_str(), text.size() + 1);
    *error = copy;
}

/// The same without a std::string, for the catch blocks.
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

const char kThrew[] = "an internal error was thrown";

/// The size of brain_host in API version 1, which ends with move_capsule:
/// the smallest struct_size brain_create takes. Callbacks appended later
/// do not change it.
constexpr size_t kHostSizeV1 =
    offsetof(brain_host, move_capsule) + sizeof(brain_host::move_capsule);

/// brain::Host over the engine's callbacks. A null callback drops the
/// call: rig writes report false, a sensor gives no answer.
class CallbackHost : public brain::Host {
public:
    /// Takes the first struct_size bytes of \p host, which the caller
    /// checked is at least kHostSizeV1; members past them stay null.
    CallbackHost(const brain_host *host, const brain::Program &program)
        : _program(program)
    {
        std::memset(&_host, 0, sizeof(_host));
        if (host)
            std::memcpy(&_host, host,
                        std::min(size_t(host->struct_size), sizeof(_host)));
        // A callback appended after version 1 counts only when the
        // caller's struct holds all of it.
        const size_t given = host ? size_t(host->struct_size) : 0;
        if (given < offsetof(brain_host, drag_released) +
                        sizeof(brain_host::drag_released))
            _host.drag_released = nullptr;
        if (given < offsetof(brain_host, move_capsule_output) +
                        sizeof(brain_host::move_capsule_output))
            _host.move_capsule_output = nullptr;
        _host.struct_size = uint32_t(sizeof(_host));
        size_t payloadMax = 0;
        for (const brain::OutputDef &output : program.outputs)
            payloadMax = std::max(payloadMax, output.payloadSlots.size());
        _payload.resize(payloadMax);
    }

    bool SetRigInput(uint32_t input, uint8_t hostKind,
                     const void *data) override
    {
        return _host.set_rig_input &&
               _host.set_rig_input(_host.ctx, input, hostKind, data) != 0;
    }

    bool ResetRigInput(uint32_t input) override
    {
        return _host.reset_rig_input &&
               _host.reset_rig_input(_host.ctx, input) != 0;
    }

    void CommitRigInputs() override
    {
        if (_host.commit_rig_inputs)
            _host.commit_rig_inputs(_host.ctx);
    }

    /// The callback's result arrives preset to the zero of the sensor's
    /// result slot type with confidence 1, so a host may fill only the
    /// components. An answer of an unknown type is no answer.
    bool QuerySensor(uint32_t sensor, brain::Value *result,
                     float *confidence) override
    {
        if (!_host.query_sensor || sensor >= _program.sensors.size())
            return false;
        const uint32_t slot = _program.sensors[sensor].resultSlot;
        brain_value answer;
        FromValue(brain::Value::Zero(slot < _program.slots.size()
                                         ? _program.slots[slot].type
                                         : brain::ValueType::Float),
                  &answer);
        float answerConfidence = 1;
        if (!_host.query_sensor(_host.ctx, sensor, &answer, &answerConfidence))
            return false;
        brain::Value value;
        if (!ToValue(&answer, &value))
            return false;
        *result = value;
        *confidence = answerConfidence;
        return true;
    }

    void EmitEvent(uint32_t output, brain::EventPhase phase,
                   const brain::Value *payload, size_t payloadCount) override
    {
        if (!_host.emit_event)
            return;
        if (payloadCount > _payload.size())
            _payload.resize(payloadCount);
        for (size_t k = 0; k < payloadCount; ++k)
            FromValue(payload[k], &_payload[k]);
        _host.emit_event(_host.ctx, output, uint8_t(phase),
                         payloadCount ? _payload.data() : nullptr, payloadCount);
    }

    void MoveCapsule(const float velocity[3], float dt) override
    {
        if (_host.move_capsule)
            _host.move_capsule(_host.ctx, velocity, dt);
    }

    void MoveCapsuleOutput(uint32_t output, const float velocity[3],
                           float dt) override
    {
        if (_host.move_capsule_output)
            _host.move_capsule_output(_host.ctx, output, velocity, dt);
        else if (_host.move_capsule)
            _host.move_capsule(_host.ctx, velocity, dt);
    }

    void OnDragReleased(uint32_t rigInput, const brain::Value &value,
                        brain::ManipCommit commit) override
    {
        if (!_host.drag_released)
            return;
        brain_value v;
        FromValue(value, &v);
        _host.drag_released(_host.ctx, rigInput, &v, uint8_t(commit));
    }

private:
    brain_host _host;
    const brain::Program &_program;
    std::vector<brain_value> _payload; // sized once; a tick allocates nothing
};

uint32_t
Count(size_t size)
{
    return size < size_t(BRAIN_NONE) ? uint32_t(size) : BRAIN_NONE - 1;
}

/// Index of the first element of \p table labelled \p label.
template <class Table>
uint32_t
FindLabel(const Table &table, const char *label)
{
    if (!label)
        return BRAIN_NONE;
    for (size_t i = 0; i < table.size(); ++i)
        if (table[i].label == label)
            return uint32_t(i);
    return BRAIN_NONE;
}

const brain::Program *
Get(const brain_program *program)
{
    return program ? program->program.get() : nullptr;
}

} // namespace

namespace {

using brain_c_internal::Core;

/// \p count as the uint32_t a C caller gets, and at most \p cap entries
/// of \p from copied to \p to.
uint32_t
CopyIndices(const uint32_t *from, size_t count, uint32_t *to, uint32_t cap)
{
    if (to)
        for (size_t k = 0; k < count && k < cap; ++k)
            to[k] = from[k];
    return Count(count);
}

} // namespace

extern "C" {

uint32_t
BRAIN_C_CALL brain_api_version(void)
{
    return BRAIN_C_API_VERSION;
}

int
BRAIN_C_CALL brain_api_has(const char *name)
{
    if (!name)
        return 0;
    // The names come from the headers at configure time
    // (cmake/brainCApiFunctions.cmake), so they cannot drift from them.
    static const char *const kNames[] = {
#include "brain_c_functions.inc"
#include "brain_trace_c_functions.inc"
#if defined(BRAIN_C_WITH_RIG)
#include "brain_rig_c_functions.inc"
#endif
        // The brain_host callbacks appended after the first version.
        "brain_host.drag_released",
        "brain_host.move_capsule_output",
    };
    for (const char *known : kNames)
        if (std::strcmp(known, name) == 0)
            return 1;
    return 0;
}

uint32_t
BRAIN_C_CALL brain_format_version(void)
{
    return brain::kBrainFormatVersion;
}

brain_program *
BRAIN_C_CALL brain_load(const uint8_t *bytes, size_t size, char **error)
{
    if (error)
        *error = nullptr;
    try {
        if (!bytes) {
            SetError(error, "no .brainexec bytes were given");
            return nullptr;
        }
        auto program = std::make_shared<brain::Program>();
        std::string why;
        if (!brain::ReadProgram(bytes, size, program.get(), &why)) {
            SetError(error, why);
            return nullptr;
        }
        auto handle = std::make_unique<brain_program>();
        handle->program = std::move(program);
        return handle.release();
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return nullptr;
    }
}

void
BRAIN_C_CALL brain_program_free(brain_program *program)
{
    try {
        delete program;
    } catch (...) {
    }
}

void
BRAIN_C_CALL brain_free_string(char *text)
{
    std::free(text);
}

uint64_t
BRAIN_C_CALL brain_program_rig_hash(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.tableHash : 0;
}

uint32_t
BRAIN_C_CALL brain_program_rigexec_format(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.rigexecFormatVersion : 0;
}

uint32_t
BRAIN_C_CALL brain_program_registry_abi(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.registryAbiVersion : 0;
}

double
BRAIN_C_CALL brain_program_tick_rate(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->tickRate : 0.0;
}

uint64_t
BRAIN_C_CALL brain_program_seed(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->seed : 0;
}

uint8_t
BRAIN_C_CALL brain_program_tap_type(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    if (!p || tap >= p->taps.size() || p->taps[tap].slot >= p->slots.size())
        return 0xff;
    return uint8_t(p->slots[p->taps[tap].slot].type);
}

const char *
BRAIN_C_CALL brain_program_sensor_label(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].label.c_str()
                                           : nullptr;
}

uint8_t
BRAIN_C_CALL brain_program_sensor_kind(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? uint8_t(p->sensors[sensor].kind)
                                           : uint8_t(0xff);
}

float
BRAIN_C_CALL brain_program_sensor_range(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].range : 0.0f;
}

float
BRAIN_C_CALL brain_program_sensor_fov(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].fov : 0.0f;
}

uint32_t
BRAIN_C_CALL brain_program_sensor_origin_input(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].originInput
                                           : BRAIN_NONE;
}

uint8_t
BRAIN_C_CALL brain_program_sensor_result_type(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    if (!p || sensor >= p->sensors.size() ||
        p->sensors[sensor].resultSlot >= p->slots.size())
        return 0xff;
    return uint8_t(p->slots[p->sensors[sensor].resultSlot].type);
}

uint32_t
BRAIN_C_CALL brain_program_sensor_period_ticks(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].periodTicks : 0;
}

uint32_t
BRAIN_C_CALL brain_program_sensor_filter_tag_count(const brain_program *program,
                                      uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size()
               ? Count(p->sensors[sensor].filterTags.size())
               : 0;
}

const char *
BRAIN_C_CALL brain_program_sensor_filter_tag(const brain_program *program, uint32_t sensor,
                                uint32_t tag)
{
    const brain::Program *p = Get(program);
    if (!p || sensor >= p->sensors.size() ||
        tag >= p->sensors[sensor].filterTags.size())
        return nullptr;
    return p->sensors[sensor].filterTags[tag].c_str();
}

/* 0 when an array is NULL while its count is not; a real hash is never 0.
 * A NULL name hashes as the empty name. */
uint64_t
BRAIN_C_CALL brain_hash_rig_table(const char *const *input_names, const uint8_t *input_kinds,
                     size_t input_count, const char *const *op_output_names,
                     size_t op_output_count)
{
    try {
        if ((input_count && (!input_names || !input_kinds)) ||
            (op_output_count && !op_output_names))
            return 0;
        brain::RigTable table;
        table.inputs.resize(input_count);
        for (size_t i = 0; i < input_count; ++i) {
            table.inputs[i].name = input_names[i] ? input_names[i] : "";
            table.inputs[i].hostKind = input_kinds[i];
        }
        table.opOutputs.resize(op_output_count);
        for (size_t i = 0; i < op_output_count; ++i)
            table.opOutputs[i] = op_output_names[i] ? op_output_names[i] : "";
        return brain::HashRigTable(table);
    } catch (...) {
        return 0;
    }
}

/* The comparisons and messages of brain::CheckRigPin, with the table's
 * hash already computed. rig_hash 0 says no rig is bound: the program
 * must then be pinned to none, and the versions are not compared. */
int
BRAIN_C_CALL brain_program_check_rig(const brain_program *program, uint64_t rig_hash,
                        uint32_t rigexec_format, uint32_t registry_abi,
                        char **error)
{
    if (error)
        *error = nullptr;
    try {
        const brain::Program *p = Get(program);
        if (!p) {
            SetError(error, "no program");
            return 0;
        }
        const brain::RigPin &pin = p->rig;
        std::string what;
        if (rig_hash == 0) {
            if (pin.tableHash == 0)
                return 1;
            what = "the brain was compiled against a rig but none is bound";
        } else if (pin.rigexecFormatVersion != rigexec_format) {
            what = "the brain was compiled for .rigexec format " +
                   std::to_string(pin.rigexecFormatVersion) + ", this rig is " +
                   std::to_string(rigexec_format);
        } else if (pin.registryAbiVersion != registry_abi) {
            what = "the brain was compiled for op registry ABI " +
                   std::to_string(pin.registryAbiVersion) + ", this host has " +
                   std::to_string(registry_abi);
        } else if (pin.tableHash != rig_hash) {
            what = "the rig's input and op output tables differ from the ones "
                   "the brain was compiled against";
        } else {
            return 1;
        }
        SetError(error, what + "; recompile the brain against this rig (brainc)");
        return 0;
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return 0;
    }
}

uint32_t
BRAIN_C_CALL brain_program_channel_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->channels.size()) : 0;
}

uint32_t
BRAIN_C_CALL brain_program_find_channel(const brain_program *program, const char *label)
{
    try {
        const brain::Program *p = Get(program);
        return p ? FindLabel(p->channels, label) : BRAIN_NONE;
    } catch (...) {
        return BRAIN_NONE;
    }
}

/* The string lives as long as the program. */
const char *
BRAIN_C_CALL brain_program_channel_label(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() ? p->channels[channel].label.c_str()
                                             : nullptr;
}

/* 0xff for a NULL program or a channel out of range. */
uint8_t
BRAIN_C_CALL brain_program_channel_type(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() ? uint8_t(p->channels[channel].type)
                                             : uint8_t(0xff);
}

int
BRAIN_C_CALL brain_program_channel_is_out(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() &&
           p->channels[channel].direction == brain::ChannelDirection::Out;
}

uint32_t
BRAIN_C_CALL brain_program_source_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->sources.size()) : 0;
}

uint32_t
BRAIN_C_CALL brain_program_find_source(const brain_program *program, const char *label)
{
    try {
        const brain::Program *p = Get(program);
        return p ? FindLabel(p->sources, label) : BRAIN_NONE;
    } catch (...) {
        return BRAIN_NONE;
    }
}

const char *
BRAIN_C_CALL brain_program_source_label(const brain_program *program, uint32_t source)
{
    const brain::Program *p = Get(program);
    return p && source < p->sources.size() ? p->sources[source].label.c_str()
                                           : nullptr;
}

uint32_t
BRAIN_C_CALL brain_program_tap_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->taps.size()) : 0;
}

uint32_t
BRAIN_C_CALL brain_program_tap_rig_output(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].rigOpOutput : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_tap_slot(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].slot : BRAIN_NONE;
}

const char *
BRAIN_C_CALL brain_program_tap_label(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].label.c_str() : nullptr;
}

uint32_t
BRAIN_C_CALL brain_program_output_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->outputs.size()) : 0;
}

/* The string lives as long as the program. */
const char *
BRAIN_C_CALL brain_program_output_label(const brain_program *program, uint32_t output)
{
    const brain::Program *p = Get(program);
    return p && output < p->outputs.size() ? p->outputs[output].label.c_str()
                                           : nullptr;
}

uint8_t
BRAIN_C_CALL brain_program_output_kind(const brain_program *program, uint32_t output)
{
    const brain::Program *p = Get(program);
    return p && output < p->outputs.size() ? uint8_t(p->outputs[output].kind)
                                           : uint8_t(0xff);
}

uint32_t
BRAIN_C_CALL brain_program_sensor_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->sensors.size()) : 0;
}

uint32_t
BRAIN_C_CALL brain_program_slot_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->slots.size()) : 0;
}

uint32_t
BRAIN_C_CALL brain_program_find_slot(const brain_program *program, const char *label)
{
    try {
        const brain::Program *p = Get(program);
        return p ? FindLabel(p->slots, label) : BRAIN_NONE;
    } catch (...) {
        return BRAIN_NONE;
    }
}

uint8_t
BRAIN_C_CALL brain_program_slot_type(const brain_program *program, uint32_t slot)
{
    const brain::Program *p = Get(program);
    return p && slot < p->slots.size() ? uint8_t(p->slots[slot].type)
                                       : uint8_t(0xff);
}

const char *
BRAIN_C_CALL brain_program_slot_label(const brain_program *program, uint32_t slot)
{
    const brain::Program *p = Get(program);
    return p && slot < p->slots.size() ? p->slots[slot].label.c_str() : nullptr;
}

uint32_t
BRAIN_C_CALL brain_program_machine_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->machines.size()) : 0;
}

const char *
BRAIN_C_CALL brain_program_machine_label(const brain_program *program, uint32_t machine)
{
    const brain::Program *p = Get(program);
    return p && machine < p->machines.size() ? p->machines[machine].label.c_str()
                                             : nullptr;
}

uint32_t
BRAIN_C_CALL brain_program_state_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->states.size()) : 0;
}

const char *
BRAIN_C_CALL brain_program_state_label(const brain_program *program, uint32_t state)
{
    const brain::Program *p = Get(program);
    return p && state < p->states.size() ? p->states[state].label.c_str()
                                         : nullptr;
}

} // extern "C"

namespace brain_c_internal {

/* The instance shares ownership of the program's tables: the
 * brain_program handle may be freed first. */
brain_instance *
CreateInstance(const brain_program *program, const brain_host *host,
               uint64_t seed, WrapHost wrap, char **error)
{
    if (error)
        *error = nullptr;
    try {
        if (!Get(program)) {
            SetError(error, "no program");
            return nullptr;
        }
        if (host && host->struct_size < kHostSizeV1) {
            SetError(error,
                     "brain_host.struct_size is " +
                         std::to_string(host->struct_size) +
                         "; set it to sizeof(brain_host), at least " +
                         std::to_string(kHostSizeV1));
            return nullptr;
        }
        auto core = std::make_shared<Core>();
        core->program = program->program;
        core->host = std::make_unique<CallbackHost>(host, *core->program);
        brain::Host *brainHost = core->host.get();
        if (wrap) {
            core->wrapper = wrap(brainHost);
            brainHost = core->wrapper.get();
        }
        std::string why;
        core->brain = brain::Brain::Create(core->program, brainHost, seed, &why);
        if (!core->brain) {
            SetError(error, why);
            return nullptr;
        }
        core->minds.resize(core->program->sources.size());
        auto instance = std::make_unique<brain_instance>();
        instance->core = std::move(core);
        return instance.release();
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return nullptr;
    }
}

} // namespace brain_c_internal

extern "C" {

brain_instance *
BRAIN_C_CALL brain_create(const brain_program *program, const brain_host *host,
             uint64_t seed, char **error)
{
    return brain_c_internal::CreateInstance(program, host, seed, nullptr, error);
}

/* Nothing ticks this handle's brain again, so its own upstream links go
 * first: two instances linked to each other then cannot keep each other
 * alive. Its Core lives on while another instance is linked to it. */
void
BRAIN_C_CALL brain_destroy(brain_instance *brain)
{
    try {
        if (brain) {
            Core &core = *brain->core;
            for (size_t s = 0; s < core.minds.size(); ++s) {
                if (!core.minds[s])
                    continue;
                core.brain->SetUpstream(uint32_t(s), nullptr, nullptr);
                core.minds[s].reset();
            }
        }
        delete brain;
    } catch (...) {
    }
}

int
BRAIN_C_CALL brain_push_input(brain_instance *brain, uint32_t channel,
                 const brain_value *value)
{
    return brain_push_input_from(brain, channel, 0, value);
}

int
BRAIN_C_CALL brain_push_input_from(brain_instance *brain, uint32_t channel, uint32_t source,
                      const brain_value *value)
{
    try {
        brain::Value v;
        return brain && !brain->core->failed && ToValue(value, &v) &&
               brain->core->brain->PushInput(channel, source, v);
    } catch (...) {
        return 0;
    }
}

/* A release (held 0) carries no value: value may then be NULL. */
int
BRAIN_C_CALL brain_push_drag(brain_instance *brain, uint32_t rig_input,
                const brain_value *value, int held)
{
    try {
        if (!brain || brain->core->failed)
            return 0;
        brain::Value v;
        if (held) {
            if (!ToValue(value, &v))
                return 0;
        } else if (value && !ToValue(value, &v)) {
            return 0;
        }
        return brain->core->brain->PushDrag(rig_input, v, held != 0);
    } catch (...) {
        return 0;
    }
}

int
BRAIN_C_CALL brain_feed_tap(brain_instance *brain, uint32_t tap, const brain_value *value)
{
    try {
        brain::Value v;
        return brain && !brain->core->failed && ToValue(value, &v) &&
               brain->core->brain->FeedTap(tap, v);
    } catch (...) {
        return 0;
    }
}

int
BRAIN_C_CALL brain_set_upstream(brain_instance *brain, uint32_t source,
                   const brain_instance *mind, char **error)
{
    if (error)
        *error = nullptr;
    try {
        if (!brain) {
            SetError(error, "no brain");
            return 0;
        }
        Core &core = *brain->core;
        if (mind && mind->core == brain->core) {
            SetError(error, "a brain cannot be its own upstream mind");
            return 0;
        }
        std::string why;
        if (!core.brain->SetUpstream(
                source, mind ? mind->core->brain.get() : nullptr, &why)) {
            SetError(error, why);
            return 0;
        }
        // Holding the mind's Core keeps what this brain reads alive after
        // the mind's own handle is destroyed.
        core.minds[source] = mind ? mind->core : nullptr;
        return 1;
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return 0;
    }
}

int
BRAIN_C_CALL brain_set_source_enabled(brain_instance *brain, uint32_t source, int enabled)
{
    try {
        return brain && !brain->core->failed &&
               brain->core->brain->SetSourceEnabled(source, enabled != 0);
    } catch (...) {
        return 0;
    }
}

int
BRAIN_C_CALL brain_get_source_enabled(const brain_instance *brain, uint32_t source)
{
    return brain && brain->core->brain->GetSourceEnabled(source);
}

int
BRAIN_C_CALL brain_set_held(brain_instance *brain, uint32_t rig_input, int held)
{
    if (!brain || brain->core->failed)
        return 0;
    try {
        return brain->core->brain->SetHeld(rig_input, held != 0);
    } catch (...) {
        return 0;
    }
}

uint32_t
BRAIN_C_CALL brain_held_rig_inputs(const brain_instance *brain, uint32_t *inputs,
                      uint32_t cap)
{
    if (!brain)
        return 0;
    return Count(brain->core->brain->GetHeldRigInputs(inputs, inputs ? cap : 0));
}

/* A tick allocates nothing and brainRuntime throws nothing in one, so an
 * exception here came through a host callback. The step is half done:
 * the instance is failed until a restore replaces its state. */
void
BRAIN_C_CALL brain_tick(brain_instance *brain)
{
    if (!brain || brain->core->failed)
        return;
    try {
        brain->core->brain->Tick();
    } catch (const std::exception &e) {
        brain->core->Fail(e.what());
    } catch (...) {
        brain->core->Fail(nullptr);
    }
}

uint64_t
BRAIN_C_CALL brain_tick_count(const brain_instance *brain)
{
    return brain ? brain->core->brain->GetTick() : 0;
}

int
BRAIN_C_CALL brain_is_failed(const brain_instance *brain)
{
    return brain && brain->core->failed;
}

const char *
BRAIN_C_CALL brain_last_error(const brain_instance *brain)
{
    return brain ? brain->core->error : nullptr;
}

int
BRAIN_C_CALL brain_get_slot(const brain_instance *brain, uint32_t slot, brain_value *value)
{
    if (!brain || !value || slot >= brain->core->program->slots.size())
        return 0;
    FromValue(brain->core->brain->GetSlot(slot), value);
    return 1;
}

int
BRAIN_C_CALL brain_get_out_channel(const brain_instance *brain, uint32_t channel,
                      brain_value *value)
{
    if (!brain || !value)
        return 0;
    brain::Value v;
    if (!brain->core->brain->GetOutChannel(channel, &v))
        return 0;
    FromValue(v, value);
    return 1;
}

uint32_t
BRAIN_C_CALL brain_get_active_state(const brain_instance *brain, uint32_t machine)
{
    return brain ? brain->core->brain->GetActiveState(machine) : BRAIN_NONE;
}

size_t
BRAIN_C_CALL brain_snapshot(const brain_instance *brain, uint8_t *out, size_t cap)
{
    try {
        if (!brain || brain->core->failed)
            return 0;
        return brain->core->brain->Snapshot(out, out ? cap : 0);
    } catch (...) {
        return 0;
    }
}

int
BRAIN_C_CALL brain_restore(brain_instance *brain, const uint8_t *in, size_t size)
{
    try {
        if (!brain || !in || !brain->core->brain->Restore(in, size))
            return 0;
        brain->core->failed = false;
        brain->core->error[0] = 0;
        return 1;
    } catch (...) {
        return 0;
    }
}

uint32_t
BRAIN_C_CALL brain_pending_rig_resets(const brain_instance *brain, uint32_t *inputs,
                         uint32_t cap)
{
    if (!brain)
        return 0;
    const std::vector<uint32_t> &resets =
        brain->core->brain->GetPendingRigResets();
    return CopyIndices(resets.data(), resets.size(), inputs, cap);
}

uint8_t
BRAIN_C_CALL brain_program_manip_commit(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? uint8_t(p->manipCommit) : uint8_t(0xff);
}

uint32_t
BRAIN_C_CALL brain_program_manip_layer_input(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->manipLayerInput : BRAIN_NONE;
}

int
BRAIN_C_CALL brain_program_manip_pause_while_held(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p && p->manipPauseWhileHeld ? 1 : 0;
}

double
BRAIN_C_CALL brain_program_inner_rate(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->innerRate : 0.0;
}

double
BRAIN_C_CALL brain_program_output_clip_length(const brain_program *program,
                                              uint32_t output)
{
    const brain::Program *p = Get(program);
    return p && output < p->outputs.size() ? p->outputs[output].clipLength : 0.0;
}

int
BRAIN_C_CALL brain_get_clip_time(const brain_instance *brain, uint32_t output,
                                 double *seconds)
{
    if (!brain)
        return 0;
    return brain->core->brain->GetClipTime(output, seconds) ? 1 : 0;
}

int
BRAIN_C_CALL brain_get_last_rig_write(const brain_instance *brain,
                                      uint32_t rig_input, brain_value *value)
{
    if (!brain || !value)
        return 0;
    brain::Value v;
    if (!brain->core->brain->GetLastRigWrite(rig_input, &v))
        return 0;
    FromValue(v, value);
    return 1;
}

namespace {

const brain::HardwareBridgeDef *
Bridge(const brain_program *program, uint32_t bridge)
{
    const brain::Program *p = Get(program);
    return p && bridge < p->bridges.size() ? &p->bridges[bridge] : nullptr;
}

const brain::BridgeJointDef *
BridgeJoint(const brain_program *program, uint32_t bridge, uint32_t joint)
{
    const brain::HardwareBridgeDef *b = Bridge(program, bridge);
    return b && joint < b->joints.size() ? &b->joints[joint] : nullptr;
}

} // namespace

uint32_t
BRAIN_C_CALL brain_program_bridge_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->bridges.size()) : 0;
}

const char *
BRAIN_C_CALL brain_program_bridge_label(const brain_program *program,
                                        uint32_t bridge)
{
    const brain::HardwareBridgeDef *b = Bridge(program, bridge);
    return b ? b->label.c_str() : nullptr;
}

double
BRAIN_C_CALL brain_program_bridge_rate(const brain_program *program,
                                       uint32_t bridge)
{
    const brain::HardwareBridgeDef *b = Bridge(program, bridge);
    return b ? b->rate : 0.0;
}

uint32_t
BRAIN_C_CALL brain_program_bridge_joint_count(const brain_program *program,
                                              uint32_t bridge)
{
    const brain::HardwareBridgeDef *b = Bridge(program, bridge);
    return b ? Count(b->joints.size()) : 0;
}

const char *
BRAIN_C_CALL brain_program_bridge_hardware_joint(const brain_program *program,
                                                 uint32_t bridge, uint32_t joint)
{
    const brain::BridgeJointDef *j = BridgeJoint(program, bridge, joint);
    return j ? j->hardwareJoint.c_str() : nullptr;
}

uint8_t
BRAIN_C_CALL brain_program_bridge_joint_source(const brain_program *program,
                                               uint32_t bridge, uint32_t joint)
{
    const brain::BridgeJointDef *j = BridgeJoint(program, bridge, joint);
    return j ? uint8_t(j->source) : uint8_t(0xff);
}

uint32_t
BRAIN_C_CALL brain_program_bridge_joint_index(const brain_program *program,
                                              uint32_t bridge, uint32_t joint)
{
    const brain::BridgeJointDef *j = BridgeJoint(program, bridge, joint);
    return j ? j->index : BRAIN_NONE;
}

brain_joint_loop *
BRAIN_C_CALL brain_joint_loop_create(const brain_program *program,
                                     uint32_t bridge, char **error)
{
    if (error)
        *error = nullptr;
    try {
        const brain::Program *p = Get(program);
        if (!p) {
            SetError(error, "no program was given");
            return nullptr;
        }
        std::string why;
        std::unique_ptr<brain::JointLoop> loop =
            brain::JointLoop::Create(*p, bridge, &why);
        if (!loop) {
            SetError(error, why);
            return nullptr;
        }
        auto handle = std::make_unique<brain_joint_loop>();
        handle->loop = std::move(loop);
        return handle.release();
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return nullptr;
    }
}

void
BRAIN_C_CALL brain_joint_loop_destroy(brain_joint_loop *loop)
{
    try {
        delete loop;
    } catch (...) {
    }
}

uint32_t
BRAIN_C_CALL brain_joint_loop_joint_count(const brain_joint_loop *loop)
{
    return loop ? Count(loop->loop->GetJointCount()) : 0;
}

/* The loop's own calls allocate nothing and throw nothing. */
int
BRAIN_C_CALL brain_joint_loop_publish(brain_joint_loop *loop, uint64_t tick,
                                      const double *targets, uint32_t count)
{
    if (!loop)
        return 0;
    return loop->loop->PublishTargets(tick, targets, count) ? 1 : 0;
}

uint8_t
BRAIN_C_CALL brain_joint_loop_step(brain_joint_loop *loop, double dt,
                                   const double *positions,
                                   const double *velocities,
                                   const double *efforts,
                                   double *command_positions,
                                   double *command_velocities,
                                   double *command_efforts,
                                   uint8_t *command_modes, uint32_t count)
{
    if (!loop)
        return uint8_t(BRAIN_TRIP_BAD_INPUT);
    brain::JointFeedback measured;
    measured.position = positions;
    measured.velocity = velocities;
    measured.effort = efforts;
    brain::JointCommands commands;
    commands.position = command_positions;
    commands.velocity = command_velocities;
    commands.effort = command_efforts;
    // JointMode is a uint8_t numbered as brain_joint_mode.
    commands.mode = reinterpret_cast<brain::JointMode *>(command_modes);
    return uint8_t(loop->loop->Step(dt, measured, commands, count));
}

void
BRAIN_C_CALL brain_joint_loop_set_estop(brain_joint_loop *loop, int requested)
{
    if (loop)
        loop->loop->SetEStop(requested != 0);
}

int
BRAIN_C_CALL brain_joint_loop_reset(brain_joint_loop *loop,
                                    const double *positions,
                                    const double *efforts, uint32_t count)
{
    if (!loop)
        return 0;
    brain::JointFeedback measured;
    measured.position = positions;
    measured.effort = efforts;
    return loop->loop->Reset(measured, count) ? 1 : 0;
}

uint8_t
BRAIN_C_CALL brain_joint_loop_trip(const brain_joint_loop *loop)
{
    return loop ? uint8_t(loop->loop->GetTrip()) : uint8_t(BRAIN_TRIP_NONE);
}

// ---- Version 2 -----------------------------------------------------------

uint8_t
BRAIN_C_CALL brain_program_up_axis(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? uint8_t(p->upAxis) : uint8_t(0xff);
}

double
BRAIN_C_CALL brain_program_meters_per_unit(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->metersPerUnit : 0.0;
}

extern "C++" {
namespace {

template <class Table>
auto
At(const brain_program *program, Table brain::Program::*table, uint32_t index)
    -> const typename std::remove_reference_t<decltype(
        std::declval<brain::Program>().*table)>::value_type *
{
    const brain::Program *p = Get(program);
    return p && index < (p->*table).size() ? &(p->*table)[index] : nullptr;
}

} // namespace
} // extern "C++"

uint8_t
BRAIN_C_CALL brain_program_channel_semantic(const brain_program *program,
                                            uint32_t channel)
{
    const brain::ChannelDef *c = At(program, &brain::Program::channels, channel);
    return c ? uint8_t(c->semantic) : uint8_t(0xff);
}

int
BRAIN_C_CALL brain_program_channel_range(const brain_program *program,
                                         uint32_t channel, float *min, float *max)
{
    const brain::ChannelDef *c = At(program, &brain::Program::channels, channel);
    if (!c || !c->hasRange)
        return 0;
    if (min)
        *min = c->rangeMin;
    if (max)
        *max = c->rangeMax;
    return 1;
}

uint8_t
BRAIN_C_CALL brain_program_source_kind(const brain_program *program, uint32_t source)
{
    const brain::SourceDef *d = At(program, &brain::Program::sources, source);
    return d ? uint8_t(d->kind) : uint8_t(0xff);
}

int32_t
BRAIN_C_CALL brain_program_source_priority(const brain_program *program,
                                           uint32_t source)
{
    const brain::SourceDef *d = At(program, &brain::Program::sources, source);
    return d ? d->priority : 0;
}

int
BRAIN_C_CALL brain_program_source_enabled(const brain_program *program,
                                          uint32_t source)
{
    const brain::SourceDef *d = At(program, &brain::Program::sources, source);
    return d && d->enabled ? 1 : 0;
}

int
BRAIN_C_CALL brain_program_source_is_upstream(const brain_program *program,
                                              uint32_t source)
{
    const brain::SourceDef *d = At(program, &brain::Program::sources, source);
    return d && d->upstream ? 1 : 0;
}

uint8_t
BRAIN_C_CALL brain_program_tap_reduce(const brain_program *program, uint32_t tap)
{
    const brain::TapDef *t = At(program, &brain::Program::taps, tap);
    return t ? uint8_t(t->reduce) : uint8_t(0xff);
}

float
BRAIN_C_CALL brain_program_tap_confidence(const brain_program *program, uint32_t tap)
{
    const brain::TapDef *t = At(program, &brain::Program::taps, tap);
    return t ? t->confidence : 0.0f;
}

uint32_t
BRAIN_C_CALL brain_program_find_output(const brain_program *program, const char *label)
{
    const brain::Program *p = Get(program);
    return p ? FindLabel(p->outputs, label) : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_output_rig_input(const brain_program *program,
                                            uint32_t output)
{
    const brain::OutputDef *o = At(program, &brain::Program::outputs, output);
    if (!o || (o->kind != brain::OutputKind::RigBinding &&
               o->kind != brain::OutputKind::LayerDrive))
        return BRAIN_NONE;
    return o->rigInput;
}

uint32_t
BRAIN_C_CALL brain_program_output_event_window(const brain_program *program,
                                               uint32_t output)
{
    const brain::OutputDef *o = At(program, &brain::Program::outputs, output);
    return o && o->kind == brain::OutputKind::Event ? o->windowTicks : 0;
}

uint32_t
BRAIN_C_CALL brain_program_output_payload_count(const brain_program *program,
                                                uint32_t output)
{
    const brain::OutputDef *o = At(program, &brain::Program::outputs, output);
    return o && o->kind == brain::OutputKind::Event ? Count(o->payloadSlots.size())
                                                    : 0;
}

uint32_t
BRAIN_C_CALL brain_program_output_payload_slot(const brain_program *program,
                                               uint32_t output, uint32_t k)
{
    const brain::OutputDef *o = At(program, &brain::Program::outputs, output);
    if (!o || o->kind != brain::OutputKind::Event || k >= o->payloadSlots.size())
        return BRAIN_NONE;
    return o->payloadSlots[k];
}

uint8_t
BRAIN_C_CALL brain_program_output_locomotion_mode(const brain_program *program,
                                                  uint32_t output)
{
    const brain::OutputDef *o = At(program, &brain::Program::outputs, output);
    return o && o->kind == brain::OutputKind::Locomotion ? uint8_t(o->mode)
                                                         : uint8_t(0xff);
}

uint32_t
BRAIN_C_CALL brain_program_entry_machine(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->entryMachine : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_find_machine(const brain_program *program, const char *label)
{
    const brain::Program *p = Get(program);
    return p ? FindLabel(p->machines, label) : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_machine_parent_state(const brain_program *program,
                                                uint32_t machine)
{
    const brain::MachineDef *m = At(program, &brain::Program::machines, machine);
    return m ? m->parentState : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_machine_initial_state(const brain_program *program,
                                                 uint32_t machine)
{
    const brain::MachineDef *m = At(program, &brain::Program::machines, machine);
    return m ? m->initialState : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_state_machine(const brain_program *program, uint32_t state)
{
    const brain::StateDef *d = At(program, &brain::Program::states, state);
    return d ? d->machine : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_state_child_machine(const brain_program *program,
                                               uint32_t state)
{
    const brain::StateDef *d = At(program, &brain::Program::states, state);
    return d ? d->childMachine : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_find_state(const brain_program *program, uint32_t machine,
                                      const char *label)
{
    const brain::Program *p = Get(program);
    if (!p || !label)
        return BRAIN_NONE;
    if (machine == BRAIN_NONE)
        return FindLabel(p->states, label);
    if (machine >= p->machines.size())
        return BRAIN_NONE;
    for (uint32_t s : p->machines[machine].states)
        if (s < p->states.size() && p->states[s].label == label)
            return s;
    return BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_program_transition_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->transitions.size()) : 0;
}

const char *
BRAIN_C_CALL brain_program_transition_label(const brain_program *program,
                                            uint32_t transition)
{
    const brain::TransitionDef *t =
        At(program, &brain::Program::transitions, transition);
    return t ? t->label.c_str() : nullptr;
}

uint32_t
BRAIN_C_CALL brain_program_transition_target(const brain_program *program,
                                             uint32_t transition)
{
    const brain::TransitionDef *t =
        At(program, &brain::Program::transitions, transition);
    return t ? t->to : BRAIN_NONE;
}

uint32_t
BRAIN_C_CALL brain_get_fired_transitions(const brain_instance *brain,
                                         uint32_t *transitions, uint32_t cap)
{
    if (!brain)
        return 0;
    const std::vector<uint32_t> &fired = brain->core->brain->GetFiredTransitions();
    return CopyIndices(fired.data(), fired.size(), transitions,
                       transitions ? cap : 0);
}

int
BRAIN_C_CALL brain_is_blending(const brain_instance *brain, uint32_t machine)
{
    if (!brain || machine >= brain->core->program->machines.size())
        return 0;
    return brain->core->brain->IsBlending(machine) ? 1 : 0;
}

int
BRAIN_C_CALL brain_get_slot_meta(const brain_instance *brain, uint32_t slot,
                                 uint64_t *tick, float *confidence, uint32_t *source)
{
    if (!brain || slot >= brain->core->program->slots.size())
        return 0;
    const brain::SlotMeta meta = brain->core->brain->GetSlotMeta(slot);
    if (tick)
        *tick = meta.tick;
    if (confidence)
        *confidence = meta.confidence;
    if (source)
        *source = meta.source;
    return 1;
}

float
BRAIN_C_CALL brain_get_dt(const brain_instance *brain)
{
    return brain ? brain->core->brain->GetDt() : 0.0f;
}

size_t
BRAIN_C_CALL brain_snapshot_max_size(const brain_instance *brain,
                                     uint32_t drag_only_inputs)
{
    return brain ? brain->core->brain->GetSnapshotMaxSize(drag_only_inputs) : 0;
}

int
BRAIN_C_CALL brain_set_recording(brain_instance *brain, int on)
{
    // While a brain_trace is attached the recording is the recorder's.
    if (!brain || brain->core->traced)
        return 0;
    brain->core->brain->SetRecording(on != 0);
    brain->core->recording = on != 0;
    return 1;
}

int
BRAIN_C_CALL brain_is_recording(const brain_instance *brain)
{
    return brain && brain->core->recording ? 1 : 0;
}

size_t
BRAIN_C_CALL brain_recording_count(const brain_instance *brain)
{
    return brain ? brain->core->brain->GetRecording().size() : 0;
}

size_t
BRAIN_C_CALL brain_read_recording(const brain_instance *brain, size_t first,
                                  brain_input_event *events, size_t cap)
{
    if (!brain || !events)
        return 0;
    const std::vector<brain::InputEvent> &recorded =
        brain->core->brain->GetRecording();
    size_t copied = 0;
    for (size_t k = first; k < recorded.size() && copied < cap; ++k, ++copied) {
        const brain::InputEvent &e = recorded[k];
        brain_input_event &out = events[copied];
        std::memset(&out, 0, sizeof(out));
        out.kind = uint8_t(e.kind);
        out.index = e.index;
        out.tick = e.tick;
        out.source = e.source;
        out.confidence = e.confidence;
        FromValue(e.value, &out.value);
    }
    return copied;
}

void
BRAIN_C_CALL brain_clear_recording(brain_instance *brain)
{
    if (brain && !brain->core->traced)
        brain->core->brain->ClearRecording();
}

int
BRAIN_C_CALL brain_replay_next_tick(brain_instance *brain,
                                    const brain_input_event *events, size_t count)
{
    try {
        if (!brain || brain->core->failed || (!events && count))
            return 0;
        Core &core = *brain->core;
        const uint64_t next = core.brain->GetTick() + 1;
        core.replay.clear();
        for (size_t k = 0; k < count; ++k) {
            const brain_input_event &in = events[k];
            if (in.tick != next || in.kind > BRAIN_EVENT_HELD)
                continue;
            brain::InputEvent e;
            e.kind = brain::InputEvent::Kind(in.kind);
            e.tick = in.tick;
            e.index = in.index;
            e.source = in.source;
            e.confidence = in.confidence;
            // A release carries no value; an unknown type replays nothing.
            if (!ToValue(&in.value, &e.value) &&
                !(e.kind == brain::InputEvent::Kind::Drag && in.source == 0) &&
                e.kind != brain::InputEvent::Kind::SourceEnabled &&
                e.kind != brain::InputEvent::Kind::Held)
                continue;
            core.replay.push_back(e);
        }
        core.brain->ReplayNextTick(core.replay);
        return 1;
    } catch (...) {
        return 0;
    }
}

} // extern "C"
