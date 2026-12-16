/// A recorded run against the run itself: every frame read back, seeking
/// to every tick against iterating, the same run giving the same bytes,
/// re-encoding giving the same bytes, the debugger queries, embedded
/// programs, the seed check and the upgrader.

#include "traceTestUtil.h"

#include "brainTrace/codec.h"

#include <algorithm>

using namespace traceTest;

namespace {

/// "kind index" of a recorded call, and of a MockHost call text.
std::string
CallKey(const HostCall &c)
{
    std::string key = HostCallKindName(c.kind);
    if (c.kind != HostCallKind::CommitRigInputs && c.kind != HostCallKind::MoveCapsule)
        key += " " + std::to_string(c.index);
    return key;
}

std::vector<std::string>
MockKeys(const std::string &joined)
{
    std::vector<std::string> keys;
    size_t start = 0;
    while (start < joined.size()) {
        size_t end = joined.find("; ", start);
        if (end == std::string::npos)
            end = joined.size();
        const std::string call = joined.substr(start, end - start);
        start = end + 2;
        const size_t space = call.find(' ');
        const std::string kind = call.substr(0, space);
        if (kind == "commit" || kind == "capsule") {
            keys.push_back(kind);
            continue;
        }
        const size_t next = call.find(' ', space + 1);
        keys.push_back(kind + " " + call.substr(space + 1, next - space - 1));
    }
    return keys;
}

void
CheckAgainstRun(const Run &run, const TraceReader &reader)
{
    CHECK(reader.GetFrameCount() == run.observed.size());
    TraceState state;
    bool ok = reader.Seek(reader.GetFirstTick(), &state);
    CHECK(ok);
    size_t calls = 0, mockCalls = 0;
    for (uint64_t t = reader.GetFirstTick(); ok; ++t) {
        CHECK_MSG(SameState(state, run.observed[t]), "tick %llu", (unsigned long long)t);
        TraceState sought;
        CHECK(reader.Seek(t, &sought));
        CHECK_MSG(SameState(sought, state), "seek to tick %llu", (unsigned long long)t);
        if (t > reader.GetFirstTick()) {
            std::vector<std::string> keys;
            for (const HostCall &c : state.frame.hostCalls)
                keys.push_back(CallKey(c));
            CHECK_MSG(keys == MockKeys(run.calls[t]), "host calls of tick %llu",
                      (unsigned long long)t);
            calls += keys.size();
            mockCalls += MockKeys(run.calls[t]).size();
        }
        if (state.frame.keyframe)
            CHECK(state.frame.snapshot == run.snapshots[t]);
        ok = reader.Step(&state);
    }
    CHECK(calls == mockCalls && calls > 1000);
}

void
TestRoundTrip()
{
    RunOptions o;
    o.ticks = 600;
    o.trace.keyframeInterval = 60;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader = OpenOrDie(run.stream.bytes, run.program);
    CHECK(!reader.IsTruncated());
    CHECK_MSG(reader.GetWarning().empty(), "%s", reader.GetWarning().c_str());
    CHECK(reader.ProgramMatches());
    CHECK(reader.GetFirstTick() == 0 && reader.GetLastTick() == 600);
    CHECK(reader.GetKeyframeCount() == 11);
    CheckAgainstRun(run, reader);

    // Inputs: every recorded event is stamped with its frame's tick, taps
    // carried over a capture show up, and every kind was recorded.
    size_t kinds[5] = {};
    size_t carried = 0;
    TraceFrame frame;
    for (size_t k = 0; k < reader.GetFrameCount(); ++k) {
        CHECK(reader.GetFrame(k, &frame));
        for (const InputEvent &e : frame.inputs) {
            CHECK(e.tick == frame.tick);
            ++kinds[uint8_t(e.kind)];
        }
        carried += frame.carried;
    }
    for (size_t k = 0; k < 5; ++k)
        CHECK_MSG(kinds[k] > 0, "no input of kind %zu", k);
    CHECK(carried > 0);

    // The same run gives the same bytes; the ring saved whole gives the
    // stream's bytes; decoding and encoding again gives them too.
    Run again;
    CHECK(again.Go(o));
    CHECK(again.stream.bytes == run.stream.bytes);
    TraceMemoryOutput saved;
    std::string error;
    CHECK(run.recorder.SaveRing(&saved, &error));
    CHECK(saved.bytes == run.stream.bytes);
    std::vector<TraceFrame> frames(reader.GetFrameCount());
    for (size_t k = 0; k < frames.size(); ++k)
        CHECK(reader.GetFrame(k, &frames[k]));
    std::vector<uint8_t> encoded;
    CHECK(traceCodec::EncodeTrace(reader.GetHeader(), frames, &encoded, &error));
    CHECK(encoded == run.stream.bytes);

    // A Brain::SetHeld input (Kind::Held) encodes, decodes and prints.
    {
        std::vector<TraceFrame> held = frames;
        InputEvent e;
        e.kind = InputEvent::Kind::Held;
        e.tick = held[3].tick;
        e.index = 40;
        e.source = 1;
        held[3].inputs.push_back(e);
        std::vector<uint8_t> bytes;
        CHECK(traceCodec::EncodeTrace(reader.GetHeader(), held, &bytes, &error));
        TraceReader back = OpenOrDie(bytes, run.program);
        TraceFrame f;
        CHECK(back.GetFrame(3, &f) && !f.inputs.empty());
        CHECK(f.inputs.back().kind == InputEvent::Kind::Held &&
              f.inputs.back().index == 40 && f.inputs.back().source == 1);
        CHECK(FormatInputEvent(f.inputs.back()) == "held 40 hold");
    }

    // A run that drains as it goes writes the same file.
    RunOptions drained = o;
    drained.drainEvery = 25;
    Run streamed;
    CHECK(streamed.Go(drained));
    CHECK(streamed.stream.bytes == run.stream.bytes);

    // Without the recorder, the run is the same.
    RunOptions plain = o;
    plain.record = false;
    Run bare;
    CHECK(bare.Go(plain));
    CHECK(bare.snapshots == run.snapshots);
    CHECK(bare.calls == run.calls);

    // Verify passes.
    const VerifyReport report = VerifyTrace(reader, run.program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());
    CHECK(report.ticksChecked == 600 && report.restores == 1 && report.programMatches);
}

void
TestSeekEverywhere()
{
    // 2000 ticks with keyframe intervals of every kind, one drawn at random.
    Rng rng(99);
    const uint32_t intervals[] = {1, 2, 7, 60, 97, 250, 5000,
                                  uint32_t(3 + rng.Next() % 200)};
    for (const uint32_t interval : intervals) {
        RunOptions o;
        o.ticks = 2000;
        o.trace.keyframeInterval = interval;
        Run run;
        CHECK(run.Go(o));
        TraceReader reader = OpenOrDie(run.stream.bytes, run.program);
        CHECK(reader.GetFrameCount() == 2001);
        CHECK_MSG(reader.GetKeyframeCount() == 1 + 2000 / interval, "interval %u",
                  interval);
        CheckAgainstRun(run, reader);
        // Seeks in random order.
        for (int k = 0; k < 200; ++k) {
            const uint64_t t = rng.Next() % 2001;
            TraceState state;
            CHECK(reader.Seek(t, &state));
            CHECK(SameState(state, run.observed[t]));
        }
        TraceState none;
        CHECK(!reader.Seek(2001, &none));
        CHECK(reader.FindFrame(2001) == TraceReader::npos);
    }
}

void
TestQueries()
{
    RunOptions o;
    o.ticks = 900;
    o.trace.keyframeInterval = 45;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader = OpenOrDie(run.stream.bytes, run.program);
    const Program &p = *run.program;

    // When did slot X last change, against the observed values.
    for (uint32_t slot = 0; slot < p.slots.size(); ++slot) {
        for (uint64_t t = 0; t <= 900; t += 37) {
            uint64_t expected = 0;
            for (uint64_t u = 1; u <= t; ++u)
                if (run.observed[u].slots[slot] != run.observed[u - 1].slots[slot])
                    expected = u;
            uint64_t got = ~uint64_t(0);
            CHECK(reader.LastSlotChange(slot, t, &got));
            CHECK_MSG(got == expected, "slot %u before %llu: %llu, not %llu", slot,
                      (unsigned long long)t, (unsigned long long)got,
                      (unsigned long long)expected);
        }
    }
    uint64_t ignored = 0;
    CHECK(!reader.LastSlotChange(uint32_t(p.slots.size()), 10, &ignored));

    // Which transition fired when machine M entered state S.
    size_t entries = 0;
    for (uint32_t s = 0; s < p.states.size(); ++s) {
        const uint32_t m = p.states[s].machine;
        std::vector<TraceStateEntry> expected;
        for (uint64_t t = 1; t <= 900; ++t) {
            bool byTransition = false;
            for (const uint32_t tr : run.observed[t].frame.fired) {
                if (p.transitions[tr].to == s) {
                    expected.push_back({t, tr});
                    byTransition = true;
                }
            }
            if (!byTransition && run.observed[t - 1].activeStates[m] != s &&
                run.observed[t].activeStates[m] == s)
                expected.push_back({t, kNone});
        }
        const std::vector<TraceStateEntry> got = reader.FindStateEntries(m, s);
        CHECK_MSG(got.size() == expected.size(), "state %u: %zu entries, not %zu", s,
                  got.size(), expected.size());
        for (size_t k = 0; k < got.size() && k < expected.size(); ++k)
            CHECK(got[k].tick == expected[k].tick &&
                  got[k].transition == expected[k].transition);
        entries += got.size();
    }
    CHECK(entries > 20);

    // Events in a tick range, against the mock's.
    size_t expectedEvents = 0;
    for (uint64_t t = 100; t <= 700; ++t)
        for (const std::string &key : MockKeys(run.calls[t]))
            expectedEvents += key.compare(0, 6, "event ") == 0;
    const std::vector<TraceEvent> events = reader.ListEvents(100, 700);
    CHECK(events.size() == expectedEvents && expectedEvents > 5);
    for (const TraceEvent &e : events)
        CHECK(e.tick >= 100 && e.tick <= 700 && e.call.kind == HostCallKind::EmitEvent);
    CHECK(reader.ListEvents(700, 100).empty());
}

void
TestEmbeddedAndSeed()
{
    RunOptions o;
    o.ticks = 120;
    o.trace.embedProgram = true;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader;
    std::string error;
    CHECK(reader.Open(run.stream.bytes, nullptr, &error));
    CHECK(reader.GetProgram() && reader.ProgramMatches());
    CHECK(!reader.GetHeader().embeddedProgram.empty());
    CHECK(VerifyTrace(reader, reader.GetProgram()).ok);

    // Without the program and without embedding, the trace still reads.
    RunOptions bare;
    bare.ticks = 30;
    Run noProgram;
    CHECK(noProgram.Go(bare));
    TraceReader blind;
    CHECK(blind.Open(noProgram.stream.bytes, nullptr, &error));
    CHECK(!blind.GetProgram());
    TraceState state;
    CHECK(blind.Seek(30, &state) && SameState(state, noProgram.observed[30]));

    // Another program is refused unless asked for.
    const std::shared_ptr<const Program> other = Sink::Build(8);
    CHECK(!blind.Open(noProgram.stream.bytes, other, &error));
    CHECK_MSG(error.find("not the one") != std::string::npos, "%s", error.c_str());
    CHECK(blind.Open(noProgram.stream.bytes, other, &error, true));
    CHECK(!blind.ProgramMatches());

    // A brain created with another seed than the options say.
    MockHost mock;
    TraceHost host(&mock);
    std::unique_ptr<Brain> brain = Brain::Create(Sink::Build(), &host, 1234, &error);
    TraceRecorder recorder;
    CHECK(!recorder.Attach(brain.get(), &host, TraceOptions(), &error));
    CHECK_MSG(error.find("seed") != std::string::npos, "%s", error.c_str());
    TraceOptions seeded;
    seeded.useSeed = true;
    seeded.seed = 1234;
    CHECK(recorder.Attach(brain.get(), &host, seeded, &error));
    CHECK(recorder.GetHeader().seed == 1234);
    CHECK(!recorder.Attach(brain.get(), &host, seeded, &error));
    recorder.Detach();
    TraceOptions bad;
    bad.keyframeInterval = 0;
    CHECK(!recorder.Attach(brain.get(), &host, bad, &error));
    bad = TraceOptions();
    bad.ringBytes = 64;
    CHECK(!recorder.Attach(brain.get(), &host, bad, &error));
}

bool
BumpVersion(const std::vector<uint8_t> &image, std::vector<uint8_t> *out,
            std::string *error)
{
    (void)error;
    *out = image;
    (*out)[8] = uint8_t((*out)[8] + 1);
    return true;
}

void
TestUpgrader()
{
    RunOptions o;
    o.ticks = 20;
    Run run;
    CHECK(run.Go(o));
    std::string error;
    TraceReader reader;

    std::vector<uint8_t> newer = run.stream.bytes;
    newer[8] = uint8_t(kTraceFormatVersion + 1);
    CHECK(!reader.Open(newer, run.program, &error));
    CHECK_MSG(error.find("newer") != std::string::npos, "%s", error.c_str());

    std::vector<uint8_t> older = run.stream.bytes;
    older[8] = 0;
    CHECK(!reader.Open(older, run.program, &error));
    CHECK_MSG(error.find("no upgrade step") != std::string::npos, "%s", error.c_str());

    // The upgrader walks a table of steps, one version at a time.
    const traceCodec::UpgradeStep steps[] = {{0, BumpVersion}};
    CHECK(traceCodec::UpgradeImage(&older, kTraceFormatVersion, steps, 1, &error));
    CHECK(older == run.stream.bytes);
    CHECK(reader.Open(older, run.program, &error));

    std::vector<uint8_t> foreign = run.stream.bytes;
    foreign[0] = 'X';
    CHECK(!reader.Open(foreign, run.program, &error));
    CHECK_MSG(error.find("magic") != std::string::npos, "%s", error.c_str());
}

} // namespace

int
main()
{
    TestRoundTrip();
    TestSeekEverywhere();
    TestQueries();
    TestEmbeddedAndSeed();
    TestUpgrader();
    return Finish("brainTraceRoundTrip");
}
