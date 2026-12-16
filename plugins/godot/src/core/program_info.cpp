#include "core/program_info.h"

namespace usdbrain {

namespace {

std::string
Label(const char *text)
{
    return text ? std::string(text) : std::string();
}

template <class T, class Get>
uint32_t
FindIn(const std::vector<T> &items, const std::string &label, Get get)
{
    for (size_t i = 0; i < items.size(); ++i)
        if (get(items[i]) == label)
            return uint32_t(i);
    return BRAIN_NONE;
}

} // namespace

std::string
TakeCString(char *text, const char *fallback)
{
    std::string result = text ? std::string(text) : std::string(fallback);
    brain_free_string(text);
    return result;
}

std::shared_ptr<const ProgramInfo>
ProgramInfo::Load(const uint8_t *bytes, size_t size, std::string *error)
{
    char *cError = nullptr;
    brain_program *program = brain_load(bytes, size, &cError);
    if (!program) {
        const std::string message = TakeCString(cError);
        if (error)
            *error = message;
        return nullptr;
    }
    auto info = std::make_shared<ProgramInfo>(_FactoryTag(0));
    ProgramInfo &p = *info;
    p._program = program;
    p._tickRate = brain_program_tick_rate(program);
    p._seed = brain_program_seed(program);
    p._rigHash = brain_program_rig_hash(program);
    p._rigexecFormat = brain_program_rigexec_format(program);
    p._registryAbi = brain_program_registry_abi(program);

    const uint32_t channels = brain_program_channel_count(program);
    p._channels.resize(channels);
    for (uint32_t i = 0; i < channels; ++i) {
        p._channels[i].label = Label(brain_program_channel_label(program, i));
        p._channels[i].type = brain_program_channel_type(program, i);
        p._channels[i].out = brain_program_channel_is_out(program, i) != 0;
    }
    const uint32_t sources = brain_program_source_count(program);
    p._sources.resize(sources);
    for (uint32_t i = 0; i < sources; ++i)
        p._sources[i] = Label(brain_program_source_label(program, i));
    const uint32_t taps = brain_program_tap_count(program);
    p._taps.resize(taps);
    for (uint32_t i = 0; i < taps; ++i) {
        p._taps[i].label = Label(brain_program_tap_label(program, i));
        p._taps[i].rigOutput = brain_program_tap_rig_output(program, i);
        p._taps[i].slot = brain_program_tap_slot(program, i);
        p._taps[i].type = brain_program_tap_type(program, i);
    }
    const uint32_t outputs = brain_program_output_count(program);
    p._outputs.resize(outputs);
    for (uint32_t i = 0; i < outputs; ++i) {
        p._outputs[i].label = Label(brain_program_output_label(program, i));
        p._outputs[i].kind = brain_program_output_kind(program, i);
#if defined(USDBRAIN_GODOT_HAS_CLIP_LENGTH)
        p._outputs[i].clipLength = brain_program_output_clip_length(program, i);
#endif
        if (p._outputs[i].kind == BRAIN_OUTPUT_EVENT)
            p._events.push_back(i);
    }
    const uint32_t sensors = brain_program_sensor_count(program);
    p._sensors.resize(sensors);
    for (uint32_t i = 0; i < sensors; ++i) {
        Sensor &s = p._sensors[i];
        s.label = Label(brain_program_sensor_label(program, i));
        s.kind = brain_program_sensor_kind(program, i);
        s.range = brain_program_sensor_range(program, i);
        s.fov = brain_program_sensor_fov(program, i);
        s.originInput = brain_program_sensor_origin_input(program, i);
        s.resultType = brain_program_sensor_result_type(program, i);
        s.periodTicks = brain_program_sensor_period_ticks(program, i);
        const uint32_t tags = brain_program_sensor_filter_tag_count(program, i);
        s.filterTags.resize(tags);
        for (uint32_t t = 0; t < tags; ++t)
            s.filterTags[t] = Label(brain_program_sensor_filter_tag(program, i, t));
    }
    const uint32_t slots = brain_program_slot_count(program);
    p._slots.resize(slots);
    for (uint32_t i = 0; i < slots; ++i) {
        p._slots[i].label = Label(brain_program_slot_label(program, i));
        p._slots[i].type = brain_program_slot_type(program, i);
    }
    const uint32_t machines = brain_program_machine_count(program);
    p._machines.resize(machines);
    for (uint32_t i = 0; i < machines; ++i)
        p._machines[i] = Label(brain_program_machine_label(program, i));
    const uint32_t states = brain_program_state_count(program);
    p._states.resize(states);
    for (uint32_t i = 0; i < states; ++i)
        p._states[i] = Label(brain_program_state_label(program, i));
    return info;
}

ProgramInfo::~ProgramInfo()
{
    brain_program_free(_program);
}

uint32_t
ProgramInfo::FindChannel(const std::string &label) const
{
    return brain_program_find_channel(_program, label.c_str());
}

uint32_t
ProgramInfo::FindSource(const std::string &label) const
{
    return brain_program_find_source(_program, label.c_str());
}

uint32_t
ProgramInfo::FindSlot(const std::string &label) const
{
    return brain_program_find_slot(_program, label.c_str());
}

uint32_t
ProgramInfo::FindOutput(const std::string &label) const
{
    return FindIn(_outputs, label, [](const Output &o) -> const std::string & {
        return o.label;
    });
}

uint32_t
ProgramInfo::FindTap(const std::string &label) const
{
    return FindIn(_taps, label,
                  [](const Tap &t) -> const std::string & { return t.label; });
}

uint32_t
ProgramInfo::FindSensor(const std::string &label) const
{
    return FindIn(_sensors, label, [](const Sensor &s) -> const std::string & {
        return s.label;
    });
}

uint32_t
ProgramInfo::FindMachine(const std::string &label) const
{
    return FindIn(_machines, label,
                  [](const std::string &m) -> const std::string & { return m; });
}

bool
ProgramInfo::CheckRig(uint64_t rigHash, uint32_t rigexecFormat,
                      uint32_t registryAbi, std::string *error) const
{
    char *cError = nullptr;
    if (brain_program_check_rig(_program, rigHash, rigexecFormat, registryAbi,
                                &cError))
        return true;
    const std::string message = TakeCString(cError);
    if (error)
        *error = message;
    return false;
}

} // namespace usdbrain
