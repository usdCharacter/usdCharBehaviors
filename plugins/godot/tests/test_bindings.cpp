// The channel adapter's sampling: Godot's get_vector / get_axis math,
// presses latched to exactly one step, held buttons, and the type checks
// made at bind time.
#include "test_support.h"

#include "core/input_bindings.h"
#include "core/program_info.h"
#include "core/values.h"

#include <cmath>
#include <cstring>

using namespace usdbrain;

TEST_SUITE(bindings)
{
    // Input.get_vector: inside the deadzone is zero, past length 1 is
    // normalised, between is remapped from (deadzone, 1) to (0, 1).
    {
        float x = 0, y = 0;
        GodotVector(0, 0.3f, 0, 0, 0.5f, &x, &y);
        CHECK(x == 0 && y == 0);
        GodotVector(0, 1, 0, 1, 0.5f, &x, &y);
        CHECK(test::Near(x, std::sqrt(0.5)) && test::Near(y, std::sqrt(0.5)));
        GodotVector(0, 0.75f, 0, 0, 0.5f, &x, &y);
        CHECK(test::Near(x, 0.5) && y == 0);
        GodotVector(1, 0, 0, 0.6f, 0.2f, &x, &y);
        const double len = std::sqrt(1.0 + 0.36);
        CHECK(test::Near(x, -1.0 / len) && test::Near(y, 0.6 / len));
        GodotVector(0, 0.5f, 0.5f, 0, 0.0f, &x, &y);
        CHECK(test::Near(x, 0.5) && test::Near(y, -0.5));
    }

    const std::vector<uint8_t> bytes = test::LoadFixture("mock.brainexec");
    CHECK(!bytes.empty());
    if (bytes.empty())
        return;
    std::string error;
    const auto program = ProgramInfo::Load(bytes.data(), bytes.size(), &error);
    CHECK_MSG(program != nullptr, "%s", error.c_str());
    if (!program)
        return;
    const uint32_t chMove = program->FindChannel("Move");
    const uint32_t chJump = program->FindChannel("Jump");
    const uint32_t chMoving = program->FindChannel("Moving");
    const uint32_t chPosition = program->FindChannel("Position");
    const uint32_t player = program->FindSource("Player");
    CHECK(chMove != BRAIN_NONE && chJump != BRAIN_NONE && chMoving != BRAIN_NONE &&
          player != BRAIN_NONE);
    CHECK(program->FindChannel("NoSuchChannel") == BRAIN_NONE);

    InputBindings bindings;
    const uint32_t left = bindings.InternAction("move_left");
    const uint32_t right = bindings.InternAction("move_right");
    const uint32_t fwd = bindings.InternAction("move_forward");
    const uint32_t back = bindings.InternAction("move_back");
    const uint32_t jump = bindings.InternAction("jump");
    CHECK(bindings.InternAction("move_left") == left); // interned once
    CHECK(bindings.GetActionCount() == 5);

    // Type and direction checks at bind time.
    {
        const uint32_t one[1] = {jump};
        CHECK(!bindings.Bind(*program, chMoving, player, BindMode::Button, one, 1, 0, &error));
        CHECK(error.find("Out channel") != std::string::npos);
        CHECK(!bindings.Bind(*program, chMove, player, BindMode::Button, one, 1, 0, &error));
        CHECK(!bindings.Bind(*program, chPosition, player, BindMode::Strength, one, 1, 0,
                             &error));
        const uint32_t two[2] = {left, right};
        CHECK(!bindings.Bind(*program, chMove, player, BindMode::Vector, two, 2, 0, &error));
        CHECK(!bindings.Bind(*program, 999, player, BindMode::Press, one, 1, 0, &error));
        CHECK(bindings.GetBindingCount() == 0);
    }

    const uint32_t four[4] = {left, right, back, fwd};
    CHECK(bindings.Bind(*program, chMove, player, BindMode::Vector, four, 4, 0.2f, &error));
    const uint32_t one[1] = {jump};
    CHECK(bindings.Bind(*program, chJump, player, BindMode::Press, one, 1, 0, &error));
    CHECK(bindings.GetBindingCount() == 2);

    ActionSample *s = bindings.GetSamples();
    brain_value v;
    // Frame 1: right held, jump pressed this frame.
    s[right].rawStrength = s[right].strength = 1;
    s[right].pressed = true;
    s[jump].pressed = s[jump].justPressed = true;
    bindings.NoteFrame();
    CHECK(bindings.PeekValue(0, &v) && v.type == BRAIN_FLOAT2 && v.f[0] == 1 && v.f[1] == 0);
    CHECK(bindings.PeekValue(1, &v) && v.type == BRAIN_EVENT && v.i == 1);
    // Frame 2: no step ran in frame 1; jump is still held but not just
    // pressed. The latched press survives until a step consumes it.
    s[jump].justPressed = false;
    bindings.NoteFrame();
    CHECK(bindings.PeekValue(1, &v));

    // Push to a real instance and tick: the event fires on that step only.
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    brain_instance *brain = brain_create(program->Get(), &host, 1, nullptr);
    CHECK(brain != nullptr);
    if (!brain)
        return;
    const uint32_t jumpSlot = program->FindSlot("jump");
    const uint32_t moveSlot = program->FindSlot("move");
    bindings.PushStep(brain);
    brain_tick(brain);
    brain_value slot;
    CHECK(brain_get_slot(brain, jumpSlot, &slot) && slot.i == 1);
    CHECK(brain_get_slot(brain, moveSlot, &slot) && slot.f[0] == 1);
    CHECK(!bindings.PeekValue(1, &v)); // consumed
    bindings.PushStep(brain);
    brain_tick(brain);
    CHECK(brain_get_slot(brain, jumpSlot, &slot) && slot.i == 0);
    // Held right keeps Move pushed on every step.
    CHECK(brain_get_slot(brain, moveSlot, &slot) && slot.f[0] == 1);

    // Two presses before one step still fire once.
    s[jump].justPressed = true;
    bindings.NoteFrame();
    bindings.NoteFrame();
    bindings.PushStep(brain);
    bindings.PushStep(brain); // the second step of the same frame: nothing
    brain_tick(brain);
    CHECK(brain_get_slot(brain, jumpSlot, &slot) && slot.i == 1);

    // Unbind removes the channel's bindings.
    CHECK(bindings.Unbind(chJump) == 1);
    CHECK(bindings.GetBindingCount() == 1);

    // Button on an event channel fires while held; Axis is pos - neg.
    InputBindings b2;
    const uint32_t a = b2.InternAction("a"), b = b2.InternAction("b");
    const uint32_t ab[2] = {a, b};
    const uint32_t chAim = program->FindChannel("Aim");
    CHECK(!b2.Bind(*program, chAim, player, BindMode::Axis, ab, 2, 0, &error));
    const uint32_t onlyA[1] = {a};
    CHECK(b2.Bind(*program, chJump, player, BindMode::Button, onlyA, 1, 0, &error));
    b2.GetSamples()[a].pressed = true;
    CHECK(b2.PeekValue(0, &v) && v.type == BRAIN_EVENT && v.i == 1);
    b2.GetSamples()[a].pressed = false;
    CHECK(b2.PeekValue(0, &v) && v.i == 0);
    brain_destroy(brain);
}
