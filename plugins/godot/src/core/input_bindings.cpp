#include "core/input_bindings.h"

#include "core/program_info.h"
#include "core/values.h"

#include <cmath>

namespace usdbrain {

void
GodotVector(float negX, float posX, float negY, float posY, float deadzone,
            float *outX, float *outY)
{
    // core/input/input.cpp, Input::get_vector.
    float x = posX - negX;
    float y = posY - negY;
    const float length = std::sqrt(x * x + y * y);
    if (length <= deadzone) {
        x = 0;
        y = 0;
    } else if (length > 1.0f) {
        x /= length;
        y /= length;
    } else {
        const float remapped = (length - deadzone) / (1.0f - deadzone);
        x *= remapped / length;
        y *= remapped / length;
    }
    *outX = x;
    *outY = y;
}

uint32_t
InputBindings::InternAction(const std::string &name)
{
    for (size_t i = 0; i < _actionNames.size(); ++i)
        if (_actionNames[i] == name)
            return uint32_t(i);
    _actionNames.push_back(name);
    _samples.emplace_back();
    return uint32_t(_actionNames.size() - 1);
}

bool
InputBindings::Bind(const ProgramInfo &program, uint32_t channel, uint32_t source,
                    BindMode mode, const uint32_t *actions, size_t actionCount,
                    float deadzone, std::string *error)
{
    const auto fail = [error](const std::string &why) {
        if (error)
            *error = why;
        return false;
    };
    const auto &channels = program.GetChannels();
    if (channel >= channels.size())
        return fail("no channel " + std::to_string(channel));
    const ProgramInfo::Channel &c = channels[channel];
    if (c.out)
        return fail("channel '" + c.label + "' is an Out channel");
    if (source >= program.GetSources().size())
        return fail("no source " + std::to_string(source));
    size_t want = 1;
    bool typeOk = false;
    switch (mode) {
    case BindMode::Button:
    case BindMode::Press:
        typeOk = c.type == BRAIN_BOOL || c.type == BRAIN_EVENT;
        break;
    case BindMode::Strength:
        typeOk = c.type == BRAIN_FLOAT;
        break;
    case BindMode::Axis:
        typeOk = c.type == BRAIN_FLOAT;
        want = 2;
        break;
    case BindMode::Vector:
        typeOk = c.type == BRAIN_FLOAT2;
        want = 4;
        break;
    }
    if (!typeOk)
        return fail("channel '" + c.label + "' is a " + ValueTypeName(c.type) +
                    ", which this binding mode cannot produce");
    if (actionCount != want || !actions)
        return fail("this binding mode takes " + std::to_string(want) + " actions");
    Binding b;
    b.channel = channel;
    b.source = source;
    b.mode = mode;
    b.channelType = c.type;
    b.deadzone = deadzone;
    for (size_t k = 0; k < want; ++k) {
        if (actions[k] >= _actionNames.size())
            return fail("action " + std::to_string(actions[k]) + " was not interned");
        b.actions[k] = actions[k];
    }
    _bindings.push_back(b);
    return true;
}

size_t
InputBindings::Unbind(uint32_t channel)
{
    size_t removed = 0;
    for (size_t i = _bindings.size(); i-- > 0;)
        if (_bindings[i].channel == channel) {
            _bindings.erase(_bindings.begin() + long(i));
            ++removed;
        }
    return removed;
}

void
InputBindings::Clear()
{
    _bindings.clear();
}

void
InputBindings::NoteFrame()
{
    for (Binding &b : _bindings)
        if (b.mode == BindMode::Press && _samples[b.actions[0]].justPressed)
            b.latched = true;
}

bool
InputBindings::Value(const Binding &b, brain_value *value) const
{
    const ActionSample *s = _samples.data();
    switch (b.mode) {
    case BindMode::Button: {
        const bool on = s[b.actions[0]].pressed;
        *value = b.channelType == BRAIN_EVENT ? MakeEvent(on) : MakeBool(on);
        return true;
    }
    case BindMode::Press:
        if (!b.latched)
            return false;
        *value = b.channelType == BRAIN_EVENT ? MakeEvent(true) : MakeBool(true);
        return true;
    case BindMode::Strength:
        *value = MakeFloat(s[b.actions[0]].strength);
        return true;
    case BindMode::Axis:
        *value = MakeFloat(s[b.actions[1]].strength - s[b.actions[0]].strength);
        return true;
    case BindMode::Vector: {
        float x = 0, y = 0;
        GodotVector(s[b.actions[0]].rawStrength, s[b.actions[1]].rawStrength,
                    s[b.actions[2]].rawStrength, s[b.actions[3]].rawStrength,
                    b.deadzone, &x, &y);
        *value = MakeFloat2(x, y);
        return true;
    }
    }
    return false;
}

bool
InputBindings::PeekValue(size_t binding, brain_value *value) const
{
    return binding < _bindings.size() && Value(_bindings[binding], value);
}

void
InputBindings::PushStep(brain_instance *brain)
{
    for (Binding &b : _bindings) {
        brain_value value;
        if (!Value(b, &value))
            continue;
        brain_push_input_from(brain, b.channel, b.source, &value);
        b.latched = false;
    }
}

} // namespace usdbrain
