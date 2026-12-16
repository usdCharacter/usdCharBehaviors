/// Recording does not perturb: the golden scripts of the end-to-end tests
/// (tests/goldenScript.h over the worked example, tests/blendBrain.h over
/// the blend brain) run bit-identically with and without a recorder, at
/// several keyframe intervals; the traces verify; a brain resumed from a
/// trace and fed the script from there matches the original run in its
/// snapshots and host calls; two recordings of one run diff as identical.

#include "blendBrain.h"
#include "goldenScript.h"

#include "brainTrace/reader.h"
#include "brainTrace/recorder.h"

#include <functional>

using namespace e2e;

namespace {

/// A Runner over a Brain whose host is a TraceHost over the LogHost, with
/// a recorder attached when asked.
class TraceRunner : public Runner {
public:
    TraceRunner(std::shared_ptr<const Program> program, uint64_t seed,
                const TraceOptions *trace)
        : _logHost(&log), _traceHost(&_logHost)
    {
        log.Bind(*program);
        std::string error;
        _brain = Brain::Create(std::move(program), &_traceHost, seed, &error);
        if (!_brain) {
            std::printf("Brain::Create: %s\n", error.c_str());
            return;
        }
        if (trace) {
            TraceOptions options = *trace;
            options.useSeed = true;
            options.seed = seed;
            _recording = _recorder.Attach(_brain.get(), &_traceHost, options, &error) &&
                         _recorder.StartStream(&out, &error);
            if (!_recording)
                std::printf("recorder: %s\n", error.c_str());
        }
    }

    bool
    Ok() const
    {
        return _brain && (_recording || !_recorder.IsAttached());
    }

    bool Push(uint32_t c, uint32_t s, const Value &v) override { return _brain->PushInput(c, s, v); }
    bool Drag(uint32_t r, const Value &v, bool held) override { return _brain->PushDrag(r, v, held); }
    bool Tap(uint32_t t, const Value &v) override { return _brain->FeedTap(t, v); }
    uint64_t GetTick() const override { return _brain->GetTick(); }
    Value GetSlot(uint32_t s) const override { return _brain->GetSlot(s); }
    uint32_t GetActiveState(uint32_t m) const override { return _brain->GetActiveState(m); }

    void
    Tick() override
    {
        log.lines.push_back("tick " + std::to_string(_brain->GetTick() + 1));
        if (_recorder.IsAttached()) {
            _recorder.Tick();
            if (_brain->GetTick() % 50 == 0) {
                std::string error;
                CHECK(_recorder.Drain(&error));
            }
        } else {
            _brain->Tick();
        }
    }

    std::vector<uint8_t>
    Snapshot() const override
    {
        std::vector<uint8_t> bytes(_brain->Snapshot(nullptr, 0));
        _brain->Snapshot(bytes.data(), bytes.size());
        return bytes;
    }

    bool
    Restore(const std::vector<uint8_t> &bytes) override
    {
        return _brain->Restore(bytes.data(), bytes.size());
    }

    bool
    Finish()
    {
        std::string error;
        const bool ok = _recorder.FinishStream(&error);
        if (!ok)
            std::printf("FinishStream: %s\n", error.c_str());
        return ok;
    }

    Brain &GetBrain() { return *_brain; }
    TraceHost &GetTraceHost() { return _traceHost; }

    TraceMemoryOutput out;

private:
    LogHost _logHost;
    TraceHost _traceHost;
    std::unique_ptr<Brain> _brain;
    TraceRecorder _recorder;
    bool _recording = false;
};

/// The inputs a feed makes, captured instead of applied, so one script
/// can drive two runners in step.
class FeedCapture : public Runner {
public:
    struct Call {
        int kind; // 0 push, 1 drag, 2 tap
        uint32_t index, source;
        Value value;
        bool held;
    };
    std::vector<Call> calls;
    uint64_t tick = 0;

    bool Push(uint32_t c, uint32_t s, const Value &v) override { calls.push_back({0, c, s, v, false}); return true; }
    bool Drag(uint32_t r, const Value &v, bool held) override { calls.push_back({1, r, 0, v, held}); return true; }
    bool Tap(uint32_t t, const Value &v) override { calls.push_back({2, t, 0, v, false}); return true; }
    void Tick() override {}
    uint64_t GetTick() const override { return tick; }
    Value GetSlot(uint32_t) const override { return Value(); }
    uint32_t GetActiveState(uint32_t) const override { return kNone; }
    std::vector<uint8_t> Snapshot() const override { return {}; }
    bool Restore(const std::vector<uint8_t> &) override { return false; }

    void
    ApplyTo(Runner *runner) const
    {
        for (const Call &c : calls) {
            if (c.kind == 0)
                CHECK(runner->Push(c.index, c.source, c.value));
            else if (c.kind == 1)
                CHECK(runner->Drag(c.index, c.value, c.held));
            else
                CHECK(runner->Tap(c.index, c.value));
        }
    }
};

using Feed = std::function<void(Runner *)>;
using MakeFeed = std::function<Feed()>;

/// The digest of every snapshot and host call of a 600-tick run, as
/// brainE2EGolden computes it.
uint64_t
RunDigest(Runner *runner, const Feed &feed, std::vector<std::vector<uint8_t>> *snapshots)
{
    uint64_t digest = kFnvBasis;
    size_t hashed = 0;
    for (uint64_t tick = 1; tick <= kGoldenTicks; ++tick) {
        feed(runner);
        runner->Tick();
        const std::vector<uint8_t> snapshot = runner->Snapshot();
        digest = Fnv(snapshot.data(), snapshot.size(), digest);
        for (; hashed < runner->log.lines.size(); ++hashed)
            digest = Fnv(runner->log.lines[hashed], digest);
        if (snapshots)
            snapshots->push_back(snapshot);
    }
    return digest;
}

void
CheckBrain(const char *name, const std::shared_ptr<const Program> &program,
           const MakeFeed &makeFeed)
{
    // Without a recorder.
    std::vector<std::vector<uint8_t>> snapshots;
    TraceRunner plain(program, program->seed, nullptr);
    CHECK(plain.Ok());
    const uint64_t digest = RunDigest(&plain, makeFeed(), &snapshots);

    std::vector<uint8_t> firstTrace;
    for (const uint32_t interval : {60u, 1u, 7u}) {
        TraceOptions options;
        options.keyframeInterval = interval;
        TraceRunner traced(program, program->seed, &options);
        CHECK(traced.Ok());
        const uint64_t tracedDigest = RunDigest(&traced, makeFeed(), nullptr);
        CHECK_MSG(tracedDigest == digest, "%s, interval %u: recording perturbed the run",
                  name, interval);
        CHECK(traced.log.lines == plain.log.lines);
        CHECK(traced.Finish());

        TraceReader reader;
        std::string error;
        CHECK(reader.Open(traced.out.bytes, program, &error));
        CHECK(reader.GetFrameCount() == kGoldenTicks + 1 && reader.GetWarning().empty());
        const VerifyReport report = VerifyTrace(reader, program);
        CHECK_MSG(report.ok, "%s, interval %u: %s", name, interval,
                  report.first.message.c_str());
        CHECK(report.ticksChecked == kGoldenTicks && report.restores == 1);
        std::printf("%s, keyframe every %u ticks: %zu bytes, verified\n", name, interval,
                    traced.out.bytes.size());
        if (interval == 60) {
            firstTrace = traced.out.bytes;
            // A second recording of the run: the same bytes, and a diff
            // that finds nothing.
            TraceRunner again(program, program->seed, &options);
            CHECK(RunDigest(&again, makeFeed(), nullptr) == digest);
            CHECK(again.Finish());
            CHECK(again.out.bytes == firstTrace);
            TraceReader other;
            CHECK(other.Open(again.out.bytes, program, &error));
            const DiffReport diff = DiffTraces(reader, other);
            CHECK(diff.identical && diff.ticksCompared == kGoldenTicks + 1);
        }
    }

    // Resume at a tick, then feed both the resumed brain and a plain run
    // the script from there.
    TraceReader reader;
    std::string error;
    CHECK(reader.Open(firstTrace, program, &error));
    for (const uint64_t at : {1ull, 60ull, 61ull, 299ull, 540ull}) {
        Feed feed = makeFeed();
        FeedCapture capture;
        TraceRunner reference(program, program->seed, nullptr);
        for (uint64_t t = 1; t <= at; ++t) {
            capture.calls.clear();
            capture.tick = reference.GetTick();
            feed(&capture);
            capture.ApplyTo(&reference);
            reference.Tick();
        }
        TraceRunner resumed(program, program->seed, nullptr);
        CHECK(reader.Resume(at, &resumed.GetBrain(), &resumed.GetTraceHost(), &error));
        CHECK(resumed.Snapshot() == snapshots[at - 1]);
        resumed.log.lines.clear();
        for (uint64_t t = at + 1; t <= at + 60 && t <= kGoldenTicks; ++t) {
            capture.calls.clear();
            capture.tick = reference.GetTick();
            feed(&capture);
            capture.ApplyTo(&reference);
            capture.ApplyTo(&resumed);
            reference.Tick();
            resumed.Tick();
            CHECK_MSG(resumed.Snapshot() == snapshots[t - 1], "%s resumed at %llu, tick %llu",
                      name, (unsigned long long)at, (unsigned long long)t);
            CHECK_MSG(resumed.LastTickLines() == reference.LastTickLines(),
                      "%s resumed at %llu, host calls of tick %llu", name,
                      (unsigned long long)at, (unsigned long long)t);
        }
    }
}

} // namespace

int
main()
{
    const ExampleBrain e = BuildExampleBrain();
    const std::shared_ptr<const Program> example = CompileDesc(e.desc);
    CHECK(example);
    if (example)
        CheckBrain("example", example, [&e]() {
            auto rng = std::make_shared<Xorshift>(kGoldenScriptSeed);
            auto drags = std::make_shared<std::vector<DragScript>>(GoldenDrags());
            return Feed([&e, rng, drags](Runner *runner) {
                GoldenFeed(e, runner, rng.get(), drags.get());
            });
        });

    const BlendBrain blend = BuildBlendBrain();
    const std::shared_ptr<const Program> blendProgram = CompileDesc(blend.desc);
    CHECK(blendProgram);
    if (blendProgram)
        CheckBrain("blend", blendProgram, [&blend]() {
            auto rng = std::make_shared<Xorshift>(kGoldenScriptSeed ^ 0x5bd1e995u);
            auto dragTicks = std::make_shared<std::vector<uint32_t>>(4, 0);
            return Feed([&blend, rng, dragTicks](Runner *runner) {
                BlendFeed(blend, runner, rng.get(), dragTicks.get());
            });
        });
    return Finish("brainTraceGolden");
}
