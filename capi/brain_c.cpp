#include "brain_c.h"

#include "brainBinary/binary.h"
#include "brainBinary/program.h"
#include "brainBinary/value.h"
#include "brainRuntime/runtime.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

/// brain_c: the C API over brainRuntime. Every entry point tolerates null
/// handles and pointers and out-of-range indices, and no C++ exception
/// leaves it: a body that throws returns the function's failure value.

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

struct brain_program {
    std::shared_ptr<const brain::Program> program;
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

/// brain::Host over the engine's callbacks. A null callback drops the
/// call: rig writes report false, a sensor gives no answer.
class CallbackHost : public brain::Host {
public:
    CallbackHost(const brain_host *host, const brain::Program &program)
        : _program(program)
    {
        std::memset(&_host, 0, sizeof(_host));
        if (host)
            _host = *host;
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

    void EmitEvent(uint32_t output, const brain::Value *payload,
                   size_t payloadCount) override
    {
        if (!_host.emit_event)
            return;
        if (payloadCount > _payload.size())
            _payload.resize(payloadCount);
        for (size_t k = 0; k < payloadCount; ++k)
            FromValue(payload[k], &_payload[k]);
        _host.emit_event(_host.ctx, output,
                         payloadCount ? _payload.data() : nullptr, payloadCount);
    }

    void MoveCapsule(const float velocity[3], float dt) override
    {
        if (_host.move_capsule)
            _host.move_capsule(_host.ctx, velocity, dt);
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

struct brain_instance {
    // Declared in this order so the brain goes before the host it calls
    // and the program it reads.
    std::shared_ptr<const brain::Program> program;
    std::unique_ptr<CallbackHost> host;
    std::unique_ptr<brain::Brain> brain;
};

extern "C" {

uint32_t
brain_api_version(void)
{
    return BRAIN_C_API_VERSION;
}

uint32_t
brain_format_version(void)
{
    return brain::kBrainFormatVersion;
}

brain_program *
brain_load(const uint8_t *bytes, size_t size, char **error)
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
brain_program_free(brain_program *program)
{
    try {
        delete program;
    } catch (...) {
    }
}

void
brain_free_string(char *text)
{
    std::free(text);
}

uint64_t
brain_program_rig_hash(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.tableHash : 0;
}

uint32_t
brain_program_rigexec_format(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.rigexecFormatVersion : 0;
}

uint32_t
brain_program_registry_abi(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->rig.registryAbiVersion : 0;
}

double
brain_program_tick_rate(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->tickRate : 0.0;
}

uint64_t
brain_program_seed(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? p->seed : 0;
}

uint8_t
brain_program_tap_type(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    if (!p || tap >= p->taps.size() || p->taps[tap].slot >= p->slots.size())
        return 0xff;
    return uint8_t(p->slots[p->taps[tap].slot].type);
}

const char *
brain_program_sensor_label(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].label.c_str()
                                           : nullptr;
}

uint8_t
brain_program_sensor_kind(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? uint8_t(p->sensors[sensor].kind)
                                           : uint8_t(0xff);
}

float
brain_program_sensor_range(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].range : 0.0f;
}

float
brain_program_sensor_fov(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].fov : 0.0f;
}

uint32_t
brain_program_sensor_origin_input(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].originInput
                                           : BRAIN_NONE;
}

uint8_t
brain_program_sensor_result_type(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    if (!p || sensor >= p->sensors.size() ||
        p->sensors[sensor].resultSlot >= p->slots.size())
        return 0xff;
    return uint8_t(p->slots[p->sensors[sensor].resultSlot].type);
}

uint32_t
brain_program_sensor_period_ticks(const brain_program *program, uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size() ? p->sensors[sensor].periodTicks : 0;
}

uint32_t
brain_program_sensor_filter_tag_count(const brain_program *program,
                                      uint32_t sensor)
{
    const brain::Program *p = Get(program);
    return p && sensor < p->sensors.size()
               ? Count(p->sensors[sensor].filterTags.size())
               : 0;
}

const char *
brain_program_sensor_filter_tag(const brain_program *program, uint32_t sensor,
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
brain_hash_rig_table(const char *const *input_names, const uint8_t *input_kinds,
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
brain_program_check_rig(const brain_program *program, uint64_t rig_hash,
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
brain_program_channel_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->channels.size()) : 0;
}

uint32_t
brain_program_find_channel(const brain_program *program, const char *label)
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
brain_program_channel_label(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() ? p->channels[channel].label.c_str()
                                             : nullptr;
}

/* 0xff for a NULL program or a channel out of range. */
uint8_t
brain_program_channel_type(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() ? uint8_t(p->channels[channel].type)
                                             : uint8_t(0xff);
}

int
brain_program_channel_is_out(const brain_program *program, uint32_t channel)
{
    const brain::Program *p = Get(program);
    return p && channel < p->channels.size() &&
           p->channels[channel].direction == brain::ChannelDirection::Out;
}

uint32_t
brain_program_source_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->sources.size()) : 0;
}

uint32_t
brain_program_find_source(const brain_program *program, const char *label)
{
    try {
        const brain::Program *p = Get(program);
        return p ? FindLabel(p->sources, label) : BRAIN_NONE;
    } catch (...) {
        return BRAIN_NONE;
    }
}

const char *
brain_program_source_label(const brain_program *program, uint32_t source)
{
    const brain::Program *p = Get(program);
    return p && source < p->sources.size() ? p->sources[source].label.c_str()
                                           : nullptr;
}

uint32_t
brain_program_tap_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->taps.size()) : 0;
}

uint32_t
brain_program_tap_rig_output(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].rigOpOutput : BRAIN_NONE;
}

uint32_t
brain_program_tap_slot(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].slot : BRAIN_NONE;
}

const char *
brain_program_tap_label(const brain_program *program, uint32_t tap)
{
    const brain::Program *p = Get(program);
    return p && tap < p->taps.size() ? p->taps[tap].label.c_str() : nullptr;
}

uint32_t
brain_program_output_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->outputs.size()) : 0;
}

/* The string lives as long as the program. */
const char *
brain_program_output_label(const brain_program *program, uint32_t output)
{
    const brain::Program *p = Get(program);
    return p && output < p->outputs.size() ? p->outputs[output].label.c_str()
                                           : nullptr;
}

uint8_t
brain_program_output_kind(const brain_program *program, uint32_t output)
{
    const brain::Program *p = Get(program);
    return p && output < p->outputs.size() ? uint8_t(p->outputs[output].kind)
                                           : uint8_t(0xff);
}

uint32_t
brain_program_sensor_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->sensors.size()) : 0;
}

uint32_t
brain_program_slot_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->slots.size()) : 0;
}

uint32_t
brain_program_find_slot(const brain_program *program, const char *label)
{
    try {
        const brain::Program *p = Get(program);
        return p ? FindLabel(p->slots, label) : BRAIN_NONE;
    } catch (...) {
        return BRAIN_NONE;
    }
}

uint8_t
brain_program_slot_type(const brain_program *program, uint32_t slot)
{
    const brain::Program *p = Get(program);
    return p && slot < p->slots.size() ? uint8_t(p->slots[slot].type)
                                       : uint8_t(0xff);
}

const char *
brain_program_slot_label(const brain_program *program, uint32_t slot)
{
    const brain::Program *p = Get(program);
    return p && slot < p->slots.size() ? p->slots[slot].label.c_str() : nullptr;
}

uint32_t
brain_program_machine_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->machines.size()) : 0;
}

const char *
brain_program_machine_label(const brain_program *program, uint32_t machine)
{
    const brain::Program *p = Get(program);
    return p && machine < p->machines.size() ? p->machines[machine].label.c_str()
                                             : nullptr;
}

uint32_t
brain_program_state_count(const brain_program *program)
{
    const brain::Program *p = Get(program);
    return p ? Count(p->states.size()) : 0;
}

const char *
brain_program_state_label(const brain_program *program, uint32_t state)
{
    const brain::Program *p = Get(program);
    return p && state < p->states.size() ? p->states[state].label.c_str()
                                         : nullptr;
}

/* The instance shares ownership of the program's tables: the
 * brain_program handle may be freed first. */
brain_instance *
brain_create(const brain_program *program, const brain_host *host,
             uint64_t seed, char **error)
{
    if (error)
        *error = nullptr;
    try {
        if (!Get(program)) {
            SetError(error, "no program");
            return nullptr;
        }
        auto instance = std::make_unique<brain_instance>();
        instance->program = program->program;
        instance->host =
            std::make_unique<CallbackHost>(host, *instance->program);
        std::string why;
        instance->brain = brain::Brain::Create(instance->program,
                                               instance->host.get(), seed, &why);
        if (!instance->brain) {
            SetError(error, why);
            return nullptr;
        }
        return instance.release();
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return nullptr;
    }
}

void
brain_destroy(brain_instance *brain)
{
    try {
        delete brain;
    } catch (...) {
    }
}

int
brain_push_input(brain_instance *brain, uint32_t channel,
                 const brain_value *value)
{
    return brain_push_input_from(brain, channel, 0, value);
}

int
brain_push_input_from(brain_instance *brain, uint32_t channel, uint32_t source,
                      const brain_value *value)
{
    try {
        brain::Value v;
        return brain && ToValue(value, &v) &&
               brain->brain->PushInput(channel, source, v);
    } catch (...) {
        return 0;
    }
}

/* A release (held 0) carries no value: value may then be NULL. */
int
brain_push_drag(brain_instance *brain, uint32_t rig_input,
                const brain_value *value, int held)
{
    try {
        if (!brain)
            return 0;
        brain::Value v;
        if (held) {
            if (!ToValue(value, &v))
                return 0;
        } else if (value && !ToValue(value, &v)) {
            return 0;
        }
        return brain->brain->PushDrag(rig_input, v, held != 0);
    } catch (...) {
        return 0;
    }
}

int
brain_feed_tap(brain_instance *brain, uint32_t tap, const brain_value *value)
{
    try {
        brain::Value v;
        return brain && ToValue(value, &v) && brain->brain->FeedTap(tap, v);
    } catch (...) {
        return 0;
    }
}

int
brain_set_upstream(brain_instance *brain, uint32_t source,
                   const brain_instance *mind, char **error)
{
    if (error)
        *error = nullptr;
    try {
        if (!brain) {
            SetError(error, "no brain");
            return 0;
        }
        if (mind == brain) {
            SetError(error, "a brain cannot be its own upstream mind");
            return 0;
        }
        std::string why;
        if (!brain->brain->SetUpstream(source, mind ? mind->brain.get() : nullptr,
                                       &why)) {
            SetError(error, why);
            return 0;
        }
        return 1;
    } catch (...) {
        SetErrorLiteral(error, kThrew);
        return 0;
    }
}

void
brain_tick(brain_instance *brain)
{
    try {
        if (brain)
            brain->brain->Tick();
    } catch (...) {
    }
}

uint64_t
brain_tick_count(const brain_instance *brain)
{
    return brain ? brain->brain->GetTick() : 0;
}

int
brain_get_slot(const brain_instance *brain, uint32_t slot, brain_value *value)
{
    if (!brain || !value || slot >= brain->program->slots.size())
        return 0;
    FromValue(brain->brain->GetSlot(slot), value);
    return 1;
}

int
brain_get_out_channel(const brain_instance *brain, uint32_t channel,
                      brain_value *value)
{
    if (!brain || !value)
        return 0;
    brain::Value v;
    if (!brain->brain->GetOutChannel(channel, &v))
        return 0;
    FromValue(v, value);
    return 1;
}

uint32_t
brain_get_active_state(const brain_instance *brain, uint32_t machine)
{
    return brain ? brain->brain->GetActiveState(machine) : BRAIN_NONE;
}

size_t
brain_snapshot(const brain_instance *brain, uint8_t *out, size_t cap)
{
    try {
        if (!brain)
            return 0;
        return brain->brain->Snapshot(out, out ? cap : 0);
    } catch (...) {
        return 0;
    }
}

int
brain_restore(brain_instance *brain, const uint8_t *in, size_t size)
{
    try {
        return brain && in && brain->brain->Restore(in, size);
    } catch (...) {
        return 0;
    }
}

} // extern "C"
