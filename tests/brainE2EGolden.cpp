// Golden determinism. The example brain runs 600 ticks on inputs drawn
// from a fixed-seed xorshift generator; the snapshot bytes of every tick
// and every host call are hashed (FNV-1a 64) into one digest, which must
// equal a constant checked in below. A second constant pins the bytes of
// the example's .brainexec, so a change of the file format is deliberate.
//
// CMake builds this source several times: against the libraries as
// built, and with every source of brainBinary, brainOps, brainCompile and
// brainRuntime compiled into the test at -O0, at -O2, at -O3 and, on
// x86-64, at -O2 with FMA instructions allowed (-mfma). The same
// constants hold for all of them; that is the in-tree check that the
// float math depends neither on the optimisation level nor on what the
// compiler may contract.
#include "e2eSupport.h"
#include "exampleBrain.h"

#include "brainBinary/binary.h"

#include <cinttypes>
#include <string>
#include <vector>

using namespace e2e;

namespace {

// Update these only for a deliberate change of behaviour or format; the
// test prints the values it computed when they differ.
const uint64_t kGoldenRunDigest = 0x0f15d0434f205535ull;
const uint64_t kGoldenBrainexecDigest = 0x6cf285ba4417dba4ull;

const uint64_t kTicks = 600;
const uint64_t kScriptSeed = 0x9e3779b97f4a7c15ull;

/// Drags the script holds, per rig input: ticks left until release.
struct DragScript {
    uint32_t rigInput;
    ValueType type;
    uint32_t ticksLeft;
};

/// One tick of scripted input. Every draw is made whether or not it is
/// used, so the stream does not depend on the brain.
void
Feed(const ExampleBrain &e, Runner *runner, Xorshift *rng,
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

} // namespace

// The FMA variant names this function itself and supplies its own main.
#ifndef BRAIN_E2E_GOLDEN_MAIN
#define BRAIN_E2E_GOLDEN_MAIN main
#endif

int
BRAIN_E2E_GOLDEN_MAIN()
{
    const ExampleBrain e = BuildExampleBrain();
    const std::shared_ptr<const Program> program = CompileDesc(e.desc);
    CHECK(program);
    if (!program)
        return Finish("brainE2EGolden");

    std::string error;
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    const uint64_t brainexecDigest = Fnv(bytes.data(), bytes.size());

    // Runs the script from a fresh brain; \p visits counts ticks spent
    // in each state.
    const auto run = [&](std::vector<uint32_t> *visits, size_t *events,
                         size_t *rigWrites) {
        uint64_t digest = kFnvBasis;
        auto runner = CppRunner::Create(program, program->seed);
        CHECK(runner);
        if (!runner)
            return digest;
        Xorshift rng(kScriptSeed);
        std::vector<DragScript> drags = {
            {ExampleBrain::kCrouchInput, ValueType::Float, 0},
            {ExampleBrain::kFootGoalInput, ValueType::Float3, 0},
            {3, ValueType::Float, 0},
        };
        size_t hashed = 0;
        for (uint64_t tick = 1; tick <= kTicks; ++tick) {
            Feed(e, runner.get(), &rng, &drags);
            runner->Tick();
            const std::vector<uint8_t> snapshot = runner->Snapshot();
            digest = Fnv(snapshot.data(), snapshot.size(), digest);
            for (; hashed < runner->log.lines.size(); ++hashed) {
                const std::string &line = runner->log.lines[hashed];
                digest = Fnv(line, digest);
                *events += line.compare(0, 6, "event ") == 0;
                *rigWrites += line.compare(0, 4, "set ") == 0;
            }
            const uint32_t state = runner->GetActiveState(e.machine);
            if (state < visits->size())
                ++(*visits)[state];
        }
        return digest;
    };

    std::vector<uint32_t> visits(program->states.size(), 0);
    size_t events = 0, rigWrites = 0;
    const uint64_t runDigest = run(&visits, &events, &rigWrites);

    // The script reaches every part of the example, so the digest covers
    // the machine, the fades, the drags and the event.
    CHECK(visits[e.ground] > 50 && visits[e.jumpState] > 50 &&
          visits[e.land] > 5);
    CHECK(events > 5);
    CHECK(rigWrites > 200);

    // A second run in this process gives the same digest.
    {
        std::vector<uint32_t> again(program->states.size(), 0);
        size_t e2 = 0, w2 = 0;
        CHECK(run(&again, &e2, &w2) == runDigest);
        CHECK(again == visits && e2 == events && w2 == rigWrites);
    }

    if (runDigest != kGoldenRunDigest || brainexecDigest != kGoldenBrainexecDigest) {
        std::printf("computed digests (states visited: ground %u, jump %u, "
                    "land %u; %zu events, %zu rig writes):\n"
                    "    const uint64_t kGoldenRunDigest = 0x%016" PRIx64 "ull;\n"
                    "    const uint64_t kGoldenBrainexecDigest = 0x%016" PRIx64
                    "ull;\n",
                    visits[e.ground], visits[e.jumpState], visits[e.land],
                    events, rigWrites, runDigest, brainexecDigest);
    }
    CHECK(runDigest == kGoldenRunDigest);
    CHECK(brainexecDigest == kGoldenBrainexecDigest);

    return Finish("brainE2EGolden");
}
