#ifndef BRAIN_TRACE_TESTS_TRACE_TEST_UTIL_H
#define BRAIN_TRACE_TESTS_TRACE_TEST_UTIL_H

/// Shared by the brainTrace tests over the brainRuntime test program
/// ("kitchen sink", libs/brainRuntime/tests/testUtil.h): a scripted run
/// with a TraceRecorder attached that also keeps what the brain showed on
/// every tick, so a test can hold the trace against the run.

#include "testUtil.h"

#include "brainTrace/reader.h"
#include "brainTrace/recorder.h"

#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace traceTest {

using namespace brain;
using namespace brainTest;

/// The brain's observable state, as a trace holds it.
inline TraceState
Observe(const Brain &brain)
{
    TraceState s;
    const Program &p = brain.GetProgram();
    s.tick = brain.GetTick();
    for (uint32_t k = 0; k < p.slots.size(); ++k) {
        s.slots.push_back(brain.GetSlot(k));
        s.slotMeta.push_back(brain.GetSlotMeta(k));
    }
    for (uint32_t m = 0; m < p.machines.size(); ++m) {
        s.activeStates.push_back(brain.GetActiveState(m));
        s.blending.push_back(brain.IsBlending(m) ? 1 : 0);
    }
    s.hasOut.assign(p.channels.size(), 0);
    s.outs.assign(p.channels.size(), Value());
    for (uint32_t c = 0; c < p.channels.size(); ++c) {
        Value v;
        if (p.channels[c].direction == ChannelDirection::Out && brain.GetOutChannel(c, &v)) {
            s.hasOut[c] = 1;
            s.outs[c] = v;
        }
    }
    s.frame.fired = brain.GetFiredTransitions();
    return s;
}

inline bool
SameMeta(const SlotMeta &a, const SlotMeta &b)
{
    return a.tick == b.tick && std::memcmp(&a.confidence, &b.confidence, 4) == 0 &&
           a.source == b.source;
}

/// Equal slots, meta, states, blend flags, out channels and fired
/// transitions.
inline bool
SameState(const TraceState &a, const TraceState &b)
{
    if (a.tick != b.tick || a.slots != b.slots || a.activeStates != b.activeStates ||
        a.blending != b.blending || a.hasOut != b.hasOut ||
        a.frame.fired != b.frame.fired || a.slotMeta.size() != b.slotMeta.size())
        return false;
    for (size_t k = 0; k < a.slotMeta.size(); ++k)
        if (!SameMeta(a.slotMeta[k], b.slotMeta[k]))
            return false;
    for (size_t k = 0; k < a.outs.size(); ++k)
        if (a.hasOut[k] && a.outs[k] != b.outs[k])
            return false;
    return true;
}

/// How a scripted run feeds the brain.
struct RunOptions {
    uint64_t ticks = 600;
    TraceOptions trace;
    bool record = true;
    /// Feed some taps between a Tick and its capture (they belong to the
    /// next tick and are carried).
    bool carry = true;
    /// Switch source 3 on and off now and then and push from it.
    bool toggleSources = true;
    /// Drain the stream every this many ticks (0: only at the end).
    uint64_t drainEvery = 0;
};

/// One scripted run of the kitchen sink.
struct Run {
    std::shared_ptr<const Program> program;
    MockHost mock;
    std::unique_ptr<TraceHost> traceHost;
    std::unique_ptr<Brain> brain;
    TraceRecorder recorder;
    TraceMemoryOutput stream;
    /// What the brain showed after every tick, tick 0 included.
    std::vector<TraceState> observed;
    /// The mock host's calls of every tick, joined.
    std::vector<std::string> calls;
    std::vector<std::vector<uint8_t>> snapshots;

    /// Inputs of \p tick on top of Sink::Feed: source switches and pushes
    /// from the switched source.
    static void
    Extra(Brain &brain, uint64_t tick, const RunOptions &o)
    {
        if (!o.toggleSources)
            return;
        if (tick % 97 == 13)
            brain.SetSourceEnabled(3, true);
        if (tick % 97 == 61)
            brain.SetSourceEnabled(3, false);
        if (brain.GetSourceEnabled(3) && tick % 3 == 0)
            brain.PushInput(Sink::kAim, 3, Value::Float(float(tick % 7) * 0.125f));
    }

    /// Taps that arrive after tick \p tick ran and before its capture.
    static void
    Late(Brain &brain, uint64_t tick, const RunOptions &o)
    {
        if (o.carry && (tick % 5 == 2 || tick % 30 == 0))
            brain.FeedTap(Sink::kContact, Value::Bool(tick % 10 == 2));
    }

    bool
    Start(const RunOptions &o, uint64_t seed = 7)
    {
        program = Sink::Build(seed);
        mock.answer = Sink::Answer;
        traceHost = std::make_unique<TraceHost>(&mock);
        std::string error;
        brain = Brain::Create(program, traceHost.get(), &error);
        if (!brain) {
            std::fprintf(stderr, "Create: %s\n", error.c_str());
            return false;
        }
        if (o.record) {
            if (!recorder.Attach(brain.get(), traceHost.get(), o.trace, &error) ||
                !recorder.StartStream(&stream, &error)) {
                std::fprintf(stderr, "recorder: %s\n", error.c_str());
                return false;
            }
        }
        observed.push_back(Observe(*brain));
        calls.push_back(mock.Take());
        snapshots.push_back(Snap(*brain));
        return true;
    }

    /// Runs one tick the way Go does.
    void
    Step(const RunOptions &o)
    {
        const uint64_t t = brain->GetTick() + 1;
        Sink::Feed(*brain, t);
        Extra(*brain, t, o);
        mock.now = t;
        brain->Tick();
        Late(*brain, t, o);
        if (o.record)
            recorder.CaptureFrame();
        observed.push_back(Observe(*brain));
        calls.push_back(mock.Take());
        snapshots.push_back(Snap(*brain));
        if (o.record && o.drainEvery && t % o.drainEvery == 0) {
            std::string error;
            CHECK(recorder.Drain(&error));
        }
    }

    /// Runs the whole script and finishes the stream.
    bool
    Go(const RunOptions &o, uint64_t seed = 7)
    {
        if (!Start(o, seed))
            return false;
        for (uint64_t t = 1; t <= o.ticks; ++t)
            Step(o);
        if (o.record) {
            std::string error;
            if (!recorder.FinishStream(&error)) {
                std::fprintf(stderr, "FinishStream: %s\n", error.c_str());
                return false;
            }
        }
        return true;
    }
};

/// Opens \p bytes; aborts the test on failure.
inline TraceReader
OpenOrDie(const std::vector<uint8_t> &bytes, std::shared_ptr<const Program> program)
{
    TraceReader reader;
    std::string error;
    if (!reader.Open(bytes, std::move(program), &error)) {
        std::fprintf(stderr, "Open: %s\n", error.c_str());
        std::exit(2);
    }
    return reader;
}

} // namespace traceTest

#endif
