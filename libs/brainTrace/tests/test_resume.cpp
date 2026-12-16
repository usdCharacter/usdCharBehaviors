/// Resuming a live brain from a trace, the rewind ring (wraparound, "the
/// last N seconds", a ring too small for a keyframe group), streams that
/// fall behind the ring, rollbacks while recording, and files cut short
/// by a crash.

#include "traceTestUtil.h"

#include "brainTrace/codec.h"

using namespace traceTest;

namespace {

void
TestResume()
{
    RunOptions o;
    o.ticks = 700;
    o.trace.keyframeInterval = 50;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader = OpenOrDie(run.stream.bytes, run.program);
    std::string error;

    for (const uint64_t at : {0ull, 1ull, 49ull, 50ull, 51ull, 333ull, 650ull, 699ull}) {
        MockHost mock;
        mock.answer = Sink::Answer;
        TraceHost host(&mock);
        std::unique_ptr<Brain> brain = Brain::Create(run.program, &host, &error);
        CHECK(reader.Resume(at, brain.get(), &host, &error));
        CHECK(brain->GetTick() == at);
        CHECK(!host.IsReplaying());
        mock.Take();
        CHECK_MSG(Snap(*brain) == run.snapshots[at], "resume at %llu",
                  (unsigned long long)at);
        // Continuing with the recorded run's inputs gives its states and
        // host calls.
        for (uint64_t t = at + 1; t <= at + 80 && t <= 700; ++t) {
            Sink::Feed(*brain, t);
            Run::Extra(*brain, t, o);
            mock.now = t;
            brain->Tick();
            Run::Late(*brain, t, o);
            CHECK_MSG(Snap(*brain) == run.snapshots[t], "resume at %llu, tick %llu",
                      (unsigned long long)at, (unsigned long long)t);
            CHECK_MSG(mock.Take() == run.calls[t], "resume at %llu, calls of tick %llu",
                      (unsigned long long)at, (unsigned long long)t);
        }
    }

    // A brain that has run elsewhere is put back as well.
    {
        MockHost mock;
        TraceHost host(&mock);
        std::unique_ptr<Brain> brain = Brain::Create(run.program, &host, &error);
        for (int k = 0; k < 40; ++k) {
            brain->PushDrag(Sink::kFreeInput, Value::Float(0.5f), true);
            brain->Tick();
        }
        CHECK(reader.Resume(420, brain.get(), &host, &error));
        CHECK(Snap(*brain) == run.snapshots[420]);
    }

    // Refusals.
    {
        TraceHost host(nullptr);
        std::unique_ptr<Brain> brain = Brain::Create(run.program, &host, &error);
        CHECK(!reader.Resume(701, brain.get(), &host, &error));
        std::unique_ptr<Brain> seeded = Brain::Create(run.program, &host, 99, &error);
        CHECK(!reader.Resume(100, seeded.get(), &host, &error));
        CHECK_MSG(error.find("seed") != std::string::npos, "%s", error.c_str());
        std::unique_ptr<Brain> other = Brain::Create(Sink::Build(8), &host, &error);
        CHECK(!reader.Resume(100, other.get(), &host, &error));
    }
}

void
CheckRingFile(const Run &run, const std::vector<uint8_t> &bytes, uint64_t firstTick,
              uint64_t lastTick)
{
    TraceReader reader = OpenOrDie(bytes, run.program);
    CHECK(!reader.IsTruncated());
    CHECK_MSG(reader.GetFirstTick() == firstTick && reader.GetLastTick() == lastTick,
              "ticks %llu..%llu, not %llu..%llu",
              (unsigned long long)reader.GetFirstTick(),
              (unsigned long long)reader.GetLastTick(), (unsigned long long)firstTick,
              (unsigned long long)lastTick);
    CHECK(reader.GetFrameCount() == lastTick - firstTick + 1);
    TraceState state;
    bool ok = reader.Seek(firstTick, &state);
    CHECK(ok && state.frame.keyframe && state.frame.seam);
    for (; ok; ok = reader.Step(&state))
        CHECK(SameState(state, run.observed[state.tick]));
    const VerifyReport report = VerifyTrace(reader, run.program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());
    CHECK(report.ticksChecked == lastTick - firstTick);
}

void
TestRing()
{
    std::string error;
    RunOptions big;
    big.ticks = 2000;
    big.trace.keyframeInterval = 30;
    Run whole;
    CHECK(whole.Go(big));

    // A 96 KiB ring wraps many times over 2000 ticks; the stream, drained
    // only at the end, gets what the ring still holds.
    RunOptions small = big;
    small.trace.ringBytes = 96 * 1024;
    Run run;
    CHECK(run.Go(small));
    const TraceRecorder &r = run.recorder;
    CHECK_MSG(r.GetRingFrameCount() < 2001 && r.GetRingFrameCount() > 30, "%zu frames, %zu bytes",
              r.GetRingFrameCount(), r.GetRingBytesUsed());
    CHECK(r.GetRingBytesUsed() <= 96 * 1024);
    CHECK(r.GetRingLastTick() == 2000);
    CHECK(r.GetRingFirstTick() % 30 == 0);
    CHECK(r.GetStreamSkippedFrames() == r.GetRingFirstTick());
    TraceMemoryOutput saved;
    CHECK(r.SaveRing(&saved, &error));
    CheckRingFile(run, saved.bytes, r.GetRingFirstTick(), 2000);
    CHECK(saved.bytes == run.stream.bytes);

    // Drained often enough, the small ring streams the whole run, the
    // same bytes as a ring that never wrapped.
    RunOptions drained = small;
    drained.drainEvery = 30;
    Run streamed;
    CHECK(streamed.Go(drained));
    CHECK(streamed.recorder.GetStreamSkippedFrames() == 0);
    CHECK(streamed.stream.bytes == whole.stream.bytes);

    // The last two seconds (120 ticks at 60 Hz).
    RunOptions seconds = big;
    seconds.trace.ringSeconds = 2.0;
    Run timed;
    CHECK(timed.Go(seconds));
    const uint64_t span =
        timed.recorder.GetRingLastTick() - timed.recorder.GetRingFirstTick() + 1;
    CHECK_MSG(span >= 120 && span < 120 + 30 + 1, "span %llu", (unsigned long long)span);
    TraceMemoryOutput lastSeconds;
    CHECK(timed.recorder.SaveRing(&lastSeconds, &error));
    CheckRingFile(timed, lastSeconds.bytes, timed.recorder.GetRingFirstTick(), 2000);

    // A ring that cannot hold a keyframe group starts new groups early.
    RunOptions tiny = big;
    tiny.trace.ringBytes = 4096;
    tiny.trace.keyframeInterval = 1000;
    Run cramped;
    CHECK(cramped.Go(tiny));
    TraceMemoryOutput crampedFile;
    CHECK(cramped.recorder.SaveRing(&crampedFile, &error));
    CheckRingFile(cramped, crampedFile.bytes, cramped.recorder.GetRingFirstTick(), 2000);
    CHECK(cramped.recorder.GetDroppedFrames() == 0);
}

void
TestRollback()
{
    std::string error;
    RunOptions o;
    o.trace.keyframeInterval = 40;
    o.drainEvery = 40;
    Run run;
    CHECK(run.Start(o));
    for (uint64_t t = 1; t <= 300; ++t)
        run.Step(o);

    // Roll back to tick 250 and run again with other inputs.
    CHECK(run.brain->Restore(run.snapshots[250].data(), run.snapshots[250].size()));
    std::vector<TraceState> redone(run.observed.begin(), run.observed.begin() + 251);
    RunOptions other = o;
    other.toggleSources = false;
    for (uint64_t t = 251; t <= 400; ++t) {
        Sink::Feed(*run.brain, t);
        run.mock.now = t;
        run.brain->Tick();
        Run::Late(*run.brain, t, other);
        run.recorder.CaptureFrame();
        redone.push_back(Observe(*run.brain));
        if (t % 40 == 0)
            CHECK(run.recorder.Drain(&error));
    }
    // A rollback of zero ticks, announced: inputs fed after the capture
    // of tick 400 are taken back by restoring that tick's state.
    std::vector<uint8_t> now = Snap(*run.brain);
    run.brain->FeedTap(Sink::kVspeed, Value::Float(2.5f));
    run.brain->PushInput(Sink::kJump, 0, Value::Event(true));
    CHECK(run.brain->Restore(now.data(), now.size()));
    run.recorder.NoteRestore();
    for (uint64_t t = 401; t <= 450; ++t) {
        Sink::Feed(*run.brain, t);
        run.mock.now = t;
        run.brain->Tick();
        run.recorder.CaptureFrame();
        redone.push_back(Observe(*run.brain));
    }
    CHECK(run.recorder.FinishStream(&error));

    // The ring holds the history the brain ended up with.
    TraceMemoryOutput saved;
    CHECK(run.recorder.SaveRing(&saved, &error));
    TraceReader reader = OpenOrDie(saved.bytes, run.program);
    CHECK(reader.GetFirstTick() == 0 && reader.GetLastTick() == 450);
    CHECK(reader.GetFrameCount() == 451);
    for (uint64_t t = 0; t <= 450; ++t) {
        TraceState state;
        CHECK(reader.Seek(t, &state));
        CHECK_MSG(SameState(state, redone[t]), "tick %llu", (unsigned long long)t);
        CHECK(state.frame.seam == (t == 0 || t == 251 || t == 401));
    }
    VerifyReport report = VerifyTrace(reader, run.program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());
    CHECK(report.restores == 3);

    // The stream had written ticks up to 279 of the first history: it
    // keeps them, and takes the second from the first keyframe after.
    TraceReader streamed = OpenOrDie(run.stream.bytes, run.program);
    CHECK(streamed.GetFirstTick() == 0 && streamed.GetLastTick() == 450);
    CHECK(streamed.GetFrameCount() == 451);
    CHECK(run.recorder.GetStreamSkippedFrames() > 0);
    for (uint64_t t = 0; t <= 450; ++t) {
        TraceState state;
        CHECK(streamed.Seek(t, &state));
        const TraceState &expected = t < 280 ? run.observed[t] : redone[t];
        CHECK_MSG(SameState(state, expected), "streamed tick %llu", (unsigned long long)t);
    }
    report = VerifyTrace(streamed, run.program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());
}

void
TestTruncated()
{
    RunOptions o;
    o.ticks = 600;
    o.trace.keyframeInterval = 60;
    Run run;
    CHECK(run.Go(o));
    const std::vector<uint8_t> &bytes = run.stream.bytes;

    // Chunk starts, from the chunk headers.
    TraceHeader header;
    size_t at = 0;
    std::string error;
    CHECK(traceCodec::DecodeHeader(bytes.data(), bytes.size(), &header, &at, &error));
    const size_t headerSize = at;
    std::vector<size_t> chunks;
    while (at + 8 <= bytes.size() && std::memcmp(bytes.data() + at, "FRMS", 4) == 0) {
        chunks.push_back(at);
        traceCodec::ByteReader in(bytes.data() + at + 4, 4);
        at += traceCodec::kChunkHeaderSize + in.U32() + traceCodec::kChecksumSize;
    }
    CHECK(chunks.size() == 11);

    const auto open = [&](size_t size, size_t frames) {
        std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + long(size));
        TraceReader reader;
        CHECK(reader.Open(cut, run.program, &error));
        CHECK_MSG(reader.GetFrameCount() == frames, "cut at %zu: %zu frames, not %zu",
                  size, reader.GetFrameCount(), frames);
        CHECK(reader.IsTruncated() && !reader.GetWarning().empty());
        const VerifyReport report = VerifyTrace(reader, run.program);
        CHECK_MSG(report.ok, "cut at %zu: %s", size, report.first.message.c_str());
    };
    open(bytes.size() - 5, 601);           // inside the trailer
    open(at + 3, 601);                     // inside the index
    open(chunks[5] + 100, 300);            // inside the sixth chunk
    open(chunks[5], 300);                  // right before it
    open(chunks[10] + 30, 600);           // inside the last (tick 600 alone)
    open(headerSize, 0);                   // nothing after the header

    TraceReader reader;
    CHECK(!reader.Open(std::vector<uint8_t>(bytes.begin(), bytes.begin() + 40),
                       run.program, &error));

    // A damaged chunk in the middle: the frames before it.
    std::vector<uint8_t> damaged = bytes;
    damaged[chunks[3] + 40] ^= 0x10;
    CHECK(reader.Open(damaged, run.program, &error));
    CHECK(reader.GetFrameCount() == 180 && reader.IsTruncated());
    CHECK_MSG(reader.GetWarning().find("checksum") != std::string::npos, "%s",
              reader.GetWarning().c_str());
}

} // namespace

int
main()
{
    TestResume();
    TestRing();
    TestRollback();
    TestTruncated();
    return Finish("brainTraceResume");
}
