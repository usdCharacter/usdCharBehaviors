// Snapshot completeness for everything format 2 added: the blend brain
// (clip time, sync groups, blend spaces, a Once clip at a slot's rate,
// inertialize pulses, drag release, the release commit) is run straight;
// at many ticks its snapshot is restored into a *fresh* brain, which then
// runs the same script on. Every later snapshot and every host call must
// be the straight run's: state the snapshot left out would show here as
// a divergence. A second variant adds manipPauseWhileHeld and SetHeld on
// a clip's weight and a layer drive's influence.
#include "blendBrain.h"
#include "e2eSupport.h"
#include "exampleBrain.h"

#include <string>
#include <vector>

using namespace e2e;

namespace {

constexpr uint64_t kTicks = 400;
constexpr uint64_t kAhead = 40;

struct Script {
    Xorshift rng{0x2545f4914f6cdd1dull};
    std::vector<uint32_t> dragTicks = std::vector<uint32_t>(4, 0);
};

/// One tick of input; with \p hostHeld, SetHeld on two inputs comes and
/// goes on a fixed pattern of ticks.
void
Feed(const BlendBrain &e, CppRunner *runner, Script *script, bool hostHeld)
{
    BlendFeed(e, runner, &script->rng, &script->dragTicks);
    if (hostHeld) {
        const uint64_t t = runner->GetTick();
        runner->GetBrain().SetHeld(BlendBrain::kIdleWeight, t % 50 < 17);
        runner->GetBrain().SetHeld(BlendBrain::kWalkLayer, t % 70 >= 40);
    }
}

void
RunVariant(bool pauseWhileHeld)
{
    BlendBrain blend = BuildBlendBrain();
    blend.desc.manipPauseWhileHeld = pauseWhileHeld;
    const std::shared_ptr<const Program> program = CompileDesc(blend.desc);
    CHECK(program);
    if (!program)
        return;

    // The straight run: per tick, the snapshot after it, the host calls
    // it made, and the script's state before it.
    auto straight = CppRunner::Create(program, program->seed);
    CHECK(straight);
    if (!straight)
        return;
    std::vector<std::vector<uint8_t>> snapshots(kTicks + 1);
    std::vector<std::vector<std::string>> calls(kTicks + 1);
    std::vector<Script> scripts(kTicks + 1);
    Script script;
    snapshots[0] = straight->Snapshot();
    size_t pulses = 0, clipSets = 0;
    for (uint64_t tick = 1; tick <= kTicks; ++tick) {
        scripts[tick - 1] = script;
        Feed(blend, straight.get(), &script, pauseWhileHeld);
        straight->Tick();
        snapshots[tick] = straight->Snapshot();
        // The bound a host sizes its buffers by holds for format 2's
        // state too (one drag-only input: kFree).
        CHECK(snapshots[tick].size() <= straight->GetBrain().GetSnapshotMaxSize(1));
        calls[tick] = straight->LastTickLines();
        for (const std::string &line : calls[tick]) {
            pulses += line.compare(0, 7, "set 13 ") == 0;
            clipSets += line.compare(0, 6, "set 3 ") == 0;
        }
    }
    CHECK(pulses > 2 && clipSets > 50);

    // From a snapshot, a fresh brain goes on exactly as the straight run.
    size_t compared = 0;
    for (uint64_t from = 1; from + kAhead <= kTicks; from += 7) {
        auto fresh = CppRunner::Create(program, program->seed);
        CHECK(fresh);
        if (!fresh)
            return;
        CHECK(fresh->Restore(snapshots[from]));
        CHECK(fresh->Snapshot() == snapshots[from]);
        // The fresh rig holds nothing yet: bring it to the straight run's
        // inputs by replaying none, and compare the brain's own state and
        // the calls from the second tick on, after the first resets.
        Script s = scripts[from];
        for (uint64_t tick = from + 1; tick <= from + kAhead; ++tick) {
            Feed(blend, fresh.get(), &s, pauseWhileHeld);
            fresh->Tick();
            const bool same = fresh->Snapshot() == snapshots[tick];
            CHECK_MSG(same, "variant %d: restored at tick %llu, diverges on tick %llu",
                      int(pauseWhileHeld), (unsigned long long)from,
                      (unsigned long long)tick);
            if (!same)
                return;
            if (tick > from + 1)
                CHECK_MSG(fresh->LastTickLines() == calls[tick],
                          "variant %d: restored at %llu, host calls differ on tick %llu",
                          int(pauseWhileHeld), (unsigned long long)from,
                          (unsigned long long)tick);
            ++compared;
        }
    }
    CHECK(compared > 1000);
}

} // namespace

int
main()
{
    RunVariant(false);
    RunVariant(true);
    return Finish("brainE2ESnapshotBlend");
}
