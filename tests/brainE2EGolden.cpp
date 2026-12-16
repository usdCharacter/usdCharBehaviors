// Golden determinism. Two brains run 600 ticks each on inputs drawn from
// a fixed-seed xorshift generator: the worked example, and the blend
// brain of blendBrain.h (clips, a sync group, a blend space parameter,
// inertialize pulses, release reports). The snapshot bytes of every tick
// and every host call are hashed (FNV-1a 64) into one digest per brain,
// which must equal a constant checked in below. Two more constants pin
// the bytes of each brain's .brainexec, so a change of the file format is
// deliberate.
//
// CMake builds this source several times: against the libraries as
// built, and with every source of brainBinary, brainOps, brainCompile and
// brainRuntime compiled into the test at -O0, at -O2, at -O3 and, on
// x86-64, at -O2 with FMA instructions allowed (-mfma). The same
// constants hold for all of them; that is the in-tree check that the
// float math depends neither on the optimisation level nor on what the
// compiler may contract.
#include "blendBrain.h"
#include "goldenScript.h"

#include "brainBinary/binary.h"

#include <cinttypes>
#include <string>
#include <vector>

using namespace e2e;

namespace {

// Update these only for a deliberate change of behaviour or format; the
// test prints the values it computed when they differ.
//
// History of the example's pair. Format 1 / snapshot layout 3:
// 0x0f15d0434f205535, 0x6cf285ba4417dba4. Format 2 changed both: the file
// gained the version 2 fields (each at its default), and the run digest
// hashes snapshots, whose layout 4 holds clip, sync and inertializer
// state, and now also the "released" lines of Host::OnDragReleased. The
// example's rig calls themselves did not change: brainE2EUpgrade pins
// their digest from the format 1 tree.
//
// Format 2 then gained the stage conventions in its tail (upAxis,
// metersPerUnit), still unreleased. That changed all four: the files hold
// nine more bytes (Y and 0.01, USD's fallbacks), and the run digests hash
// snapshots, which carry a hash of the file's bytes. No host call
// changed. The values before: 0xfee09cc694eb002d, 0xf9d230a4d3460b71,
// 0xc82198d477957517, 0x61593944a3247fa2.
//
// Snapshot layout 5 (Brain::SetHeld) then added three bytes per rig
// target, so the two run digests changed again; the files and every host
// call did not. The run digests before: 0x4e8a971969ebbd22 (example),
// 0x74c45578ddb6af26 (blend).
const uint64_t kGoldenRunDigest = 0x50c80145c78cb93dull;
const uint64_t kGoldenBrainexecDigest = 0x0e90a1ba7212a935ull;
// The blend brain, new with format 2.
const uint64_t kGoldenBlendRunDigest = 0x4ce643704b9b57ecull;
const uint64_t kGoldenBlendBrainexecDigest = 0xc5e6bf184e6e5e4eull;

/// What a scripted run reached.
struct Reached {
    std::vector<uint32_t> visits; // ticks spent in each state
    size_t events = 0, rigWrites = 0, releases = 0, clipTimes = 0, pulses = 0;

    bool
    operator==(const Reached &o) const
    {
        return visits == o.visits && events == o.events &&
               rigWrites == o.rigWrites && releases == o.releases &&
               clipTimes == o.clipTimes && pulses == o.pulses;
    }
};

/// Runs \p feed for kGoldenTicks ticks on a fresh brain of \p program and
/// returns the digest of every snapshot and host call.
template <class Feed>
uint64_t
Run(const std::shared_ptr<const Program> &program, uint32_t machine,
    Feed feed, Reached *reached)
{
    uint64_t digest = kFnvBasis;
    auto runner = CppRunner::Create(program, program->seed);
    CHECK(runner);
    if (!runner)
        return digest;
    reached->visits.assign(program->states.size(), 0);
    size_t hashed = 0;
    for (uint64_t tick = 1; tick <= kGoldenTicks; ++tick) {
        feed(runner.get());
        runner->Tick();
        const std::vector<uint8_t> snapshot = runner->Snapshot();
        digest = Fnv(snapshot.data(), snapshot.size(), digest);
        for (; hashed < runner->log.lines.size(); ++hashed) {
            const std::string &line = runner->log.lines[hashed];
            digest = Fnv(line, digest);
            reached->events += line.compare(0, 6, "event ") == 0;
            reached->rigWrites += line.compare(0, 4, "set ") == 0;
            reached->releases += line.compare(0, 9, "released ") == 0;
            reached->clipTimes += line.compare(0, 6, "set 3 ") == 0 ||
                                  line.compare(0, 6, "set 5 ") == 0;
            reached->pulses += line.compare(0, 7, "set 13 ") == 0;
        }
        const uint32_t state = runner->GetActiveState(machine);
        if (state < reached->visits.size())
            ++reached->visits[state];
    }
    return digest;
}

} // namespace

// The FMA variant names this function itself and supplies its own main.
#ifndef BRAIN_E2E_GOLDEN_MAIN
#define BRAIN_E2E_GOLDEN_MAIN main
#endif

int
BRAIN_E2E_GOLDEN_MAIN()
{
    std::string error;

    // The worked example.
    const ExampleBrain e = BuildExampleBrain();
    const std::shared_ptr<const Program> program = CompileDesc(e.desc);
    CHECK(program);
    if (!program)
        return Finish("brainE2EGolden");
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    const uint64_t brainexecDigest = Fnv(bytes.data(), bytes.size());
    const auto runExample = [&](Reached *reached) {
        Xorshift rng(kGoldenScriptSeed);
        std::vector<DragScript> drags = GoldenDrags();
        return Run(program, e.machine,
                   [&](Runner *runner) { GoldenFeed(e, runner, &rng, &drags); },
                   reached);
    };
    Reached reached;
    const uint64_t runDigest = runExample(&reached);
    // The script reaches every part of the example, so the digest covers
    // the machine, the fades, the drags and the event.
    CHECK(reached.visits[e.ground] > 50 && reached.visits[e.jumpState] > 50 &&
          reached.visits[e.land] > 5);
    CHECK(reached.events > 5 && reached.rigWrites > 200 && reached.releases > 5);
    {
        // A second run in this process gives the same digest.
        Reached again;
        CHECK(runExample(&again) == runDigest);
        CHECK(again == reached);
    }

    // The blend brain.
    const BlendBrain blend = BuildBlendBrain();
    const std::shared_ptr<const Program> blendProgram = CompileDesc(blend.desc);
    CHECK(blendProgram);
    if (!blendProgram)
        return Finish("brainE2EGolden");
    std::vector<uint8_t> blendBytes;
    CHECK(WriteProgram(*blendProgram, &blendBytes, &error));
    const uint64_t blendBrainexecDigest = Fnv(blendBytes.data(), blendBytes.size());
    const auto runBlend = [&](Reached *out) {
        Xorshift rng(kGoldenScriptSeed ^ 0x5bd1e995u);
        std::vector<uint32_t> dragTicks(4, 0);
        return Run(blendProgram, blend.machine,
                   [&](Runner *runner) { BlendFeed(blend, runner, &rng, &dragTicks); },
                   out);
    };
    Reached blendReached;
    const uint64_t blendRunDigest = runBlend(&blendReached);
    // Every state, clip times, inertialize pulses and releases are in it.
    CHECK(blendReached.visits[blend.idle] > 50 &&
          blendReached.visits[blend.move] > 50 &&
          blendReached.visits[blend.dashState] > 20);
    CHECK(blendReached.clipTimes > 300 && blendReached.pulses > 20 &&
          blendReached.releases > 5);
    {
        Reached again;
        CHECK(runBlend(&again) == blendRunDigest);
        CHECK(again == blendReached);
    }

    if (runDigest != kGoldenRunDigest || brainexecDigest != kGoldenBrainexecDigest ||
        blendRunDigest != kGoldenBlendRunDigest ||
        blendBrainexecDigest != kGoldenBlendBrainexecDigest) {
        std::printf("computed digests (example: ground %u, jump %u, land %u; "
                    "%zu events, %zu rig writes, %zu releases; blend: idle %u, "
                    "move %u, dash %u; %zu clip times, %zu pulses, %zu "
                    "releases):\n"
                    "const uint64_t kGoldenRunDigest = 0x%016" PRIx64 "ull;\n"
                    "const uint64_t kGoldenBrainexecDigest = 0x%016" PRIx64 "ull;\n"
                    "const uint64_t kGoldenBlendRunDigest = 0x%016" PRIx64 "ull;\n"
                    "const uint64_t kGoldenBlendBrainexecDigest = 0x%016" PRIx64
                    "ull;\n",
                    reached.visits[e.ground], reached.visits[e.jumpState],
                    reached.visits[e.land], reached.events, reached.rigWrites,
                    reached.releases, blendReached.visits[blend.idle],
                    blendReached.visits[blend.move],
                    blendReached.visits[blend.dashState], blendReached.clipTimes,
                    blendReached.pulses, blendReached.releases, runDigest,
                    brainexecDigest, blendRunDigest, blendBrainexecDigest);
    }
    CHECK(runDigest == kGoldenRunDigest);
    CHECK(brainexecDigest == kGoldenBrainexecDigest);
    CHECK(blendRunDigest == kGoldenBlendRunDigest);
    CHECK(blendBrainexecDigest == kGoldenBlendBrainexecDigest);

    return Finish("brainE2EGolden");
}
