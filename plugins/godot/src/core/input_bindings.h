#ifndef USDBRAIN_GODOT_CORE_INPUT_BINDINGS_H
#define USDBRAIN_GODOT_CORE_INPUT_BINDINGS_H

/// The channel adapter's engine-independent half: engine actions bound to
/// In channels, sampled once per engine frame and pushed once per fixed
/// step. The engine supplies each action's state; this decides what value
/// each bound channel gets on each step. No Godot header.

#include "brain_c.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace usdbrain {

class ProgramInfo;

/// How a binding turns its actions into a channel value.
enum class BindMode : uint8_t {
    /// Bool channel: true while the action is pressed. On an Event
    /// channel it fires on every step the action is held.
    Button = 0,
    /// Event channel: fires once, on the first step after a press. A
    /// press is latched until a step consumes it, so a press between two
    /// steps is never lost and never fires twice. On a Bool channel it is
    /// true for that one step.
    Press = 1,
    /// Float channel: the action's strength in [0, 1].
    Strength = 2,
    /// Float channel: strength(positive) - strength(negative), Godot's
    /// Input.get_axis. Actions: negative, positive.
    Axis = 3,
    /// Float2 channel: Godot's Input.get_vector over raw strengths, with
    /// circular length limiting and the deadzone remapped to [0, 1].
    /// Actions: negative x, positive x, negative y, positive y.
    Vector = 4,
};

/// One action's state for one engine frame.
struct ActionSample {
    float strength = 0;    // Input.get_action_strength
    float rawStrength = 0; // Input.get_action_raw_strength
    bool pressed = false;  // Input.is_action_pressed
    bool justPressed = false; // Input.is_action_just_pressed
};

/// Godot's Input.get_vector on raw strengths (see BindMode::Vector).
void GodotVector(float negX, float posX, float negY, float posY, float deadzone,
                 float *outX, float *outY);

/// A table of bindings. Actions are interned by name at bind time and
/// addressed by index afterwards.
class InputBindings {
public:
    /// The index of action \p name, added when new.
    uint32_t InternAction(const std::string &name);
    size_t GetActionCount() const { return _actionNames.size(); }
    const std::string &GetActionName(size_t action) const { return _actionNames[action]; }

    /// Binds \p actions (1 for Button, Press and Strength, 2 for Axis, 4
    /// for Vector, as interned indices) to In channel \p channel of
    /// \p program, pushed from \p source. \p deadzone is used by Vector
    /// only. False with the reason for an Out channel, an unknown channel,
    /// a channel type the mode cannot produce, or the wrong action count.
    bool Bind(const ProgramInfo &program, uint32_t channel, uint32_t source,
              BindMode mode, const uint32_t *actions, size_t actionCount,
              float deadzone, std::string *error);
    /// Drops every binding on \p channel; returns how many there were.
    size_t Unbind(uint32_t channel);
    void Clear();
    size_t GetBindingCount() const { return _bindings.size(); }

    /// The per-frame samples, one per interned action; the engine fills
    /// them once per frame and then calls NoteFrame. Resized by
    /// InternAction only.
    ActionSample *GetSamples() { return _samples.data(); }
    /// Latches the presses of this frame's samples.
    void NoteFrame();

    /// Pushes every binding's value for one step to \p brain, consuming
    /// latched presses. Allocates nothing.
    void PushStep(brain_instance *brain);

    /// The value a binding would push now (for tests and debug views);
    /// false when the binding pushes nothing this step.
    bool PeekValue(size_t binding, brain_value *value) const;

private:
    struct Binding {
        uint32_t channel = BRAIN_NONE;
        uint32_t source = 0;
        BindMode mode = BindMode::Button;
        uint8_t channelType = BRAIN_BOOL;
        uint32_t actions[4] = {0, 0, 0, 0};
        float deadzone = 0.5f;
        bool latched = false;
    };
    bool Value(const Binding &b, brain_value *value) const;

    std::vector<std::string> _actionNames;
    std::vector<ActionSample> _samples;
    std::vector<Binding> _bindings;
};

} // namespace usdbrain

#endif
