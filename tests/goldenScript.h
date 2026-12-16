#ifndef USDBRAIN_TESTS_GOLDEN_SCRIPT_H
#define USDBRAIN_TESTS_GOLDEN_SCRIPT_H

/// The scripted input of the golden run over the example brain, shared by
/// the golden test and the format upgrade test. Header-only.

#include "e2eSupport.h"
#include "exampleBrain.h"

#include <cstdint>
#include <vector>

namespace e2e {

inline constexpr uint64_t kGoldenTicks = 600;
inline constexpr uint64_t kGoldenScriptSeed = 0x9e3779b97f4a7c15ull;

/// Drags the script holds, per rig input: ticks left until release.
struct DragScript {
    uint32_t rigInput;
    ValueType type;
    uint32_t ticksLeft;
};

/// One tick of scripted input. Every draw is made whether or not it is
/// used, so the stream does not depend on the brain.
inline void
GoldenFeed(const ExampleBrain &e, Runner *runner, Xorshift *rng,
     std::vector<DragScript> *drags)
{
    // One draw per statement: the order of the stream is then fixed by
    // the language, not by how a compiler orders call arguments.
    const bool pushMove = !rng->OneIn(4);
    const float moveX = rng->Unit(2);
    const float moveY = rng->Unit(2);
    const Value move = Value::Float2(moveX, moveY);
    const bool aiMove = rng->OneIn(8);
    const float aiX = rng->Unit();
    const float aiY = rng->Unit();
    const Value aiValue = Value::Float2(aiX, aiY);
    const bool jump = rng->OneIn(16);
    const bool pushSpeed = rng->OneIn(2);
    const Value speed = Value::Float(rng->Unit(3));
    const bool footL = !rng->OneIn(4);
    const bool footR = !rng->OneIn(4);
    const bool feedPos = rng->OneIn(2);
    const float posX = rng->Unit();
    const float posY = rng->Unit();
    const float posZ = rng->Unit();
    const Value pos = Value::Float3(posX, posY, posZ);
    const bool feedTwice = rng->OneIn(8);

    if (pushMove)
        CHECK(runner->Push(e.chMove, e.player, move));
    if (aiMove)
        CHECK(runner->Push(e.chMove, e.ai, aiValue));
    if (jump)
        CHECK(runner->Push(e.chJump, e.player, Value::Event(true)));
    if (pushSpeed)
        CHECK(runner->Push(e.chVerticalSpeed, e.ai, speed));
    CHECK(runner->Tap(e.tapFootL, Value::Bool(footL)));
    CHECK(runner->Tap(e.tapFootR, Value::Bool(footR)));
    if (feedPos)
        CHECK(runner->Tap(e.tapContactPos, pos));
    if (feedTwice) // a second feed before the tick: the latest wins
        CHECK(runner->Tap(e.tapFootL, Value::Bool(!footL)));

    // Drags: on the crouch weight, on the foot goal, and on an input no
    // output of the brain writes.
    for (DragScript &drag : *drags) {
        const bool start = rng->OneIn(48);
        const uint32_t length = 1 + uint32_t(rng->Next() % 8);
        const float x = rng->Unit();
        const float y = rng->Unit();
        const float z = rng->Unit();
        const Value value = drag.type == ValueType::Float
                                ? Value::Float(x)
                                : Value::Float3(x, y, z);
        if (drag.ticksLeft > 0) {
            if (--drag.ticksLeft == 0)
                CHECK(runner->Drag(drag.rigInput, Value(), false));
            else
                CHECK(runner->Drag(drag.rigInput, value, true));
        } else if (start) {
            drag.ticksLeft = length;
            CHECK(runner->Drag(drag.rigInput, value, true));
        }
    }
}

/// The drags the golden script starts with: the crouch weight, the foot
/// goal, and an input no output of the example writes.
inline std::vector<DragScript>
GoldenDrags()
{
    return {
        {ExampleBrain::kCrouchInput, ValueType::Float, 0},
        {ExampleBrain::kFootGoalInput, ValueType::Float3, 0},
        {3, ValueType::Float, 0},
    };
}

} // namespace e2e

#endif
