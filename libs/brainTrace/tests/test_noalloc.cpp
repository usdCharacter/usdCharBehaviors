/// Recording allocates nothing per tick once warm: the frame, the host
/// call log, the snapshot buffer and the Brain's recording reuse their
/// storage, and the ring was allocated by Attach. This executable replaces
/// the global operator new with a counting one, so it is not built with
/// the sanitizers (which replace it themselves).

#include "traceTestUtil.h"

#include <cstdlib>
#include <new>

namespace {

bool counting = false;
size_t allocations = 0;

void *
Allocate(std::size_t size)
{
    if (counting)
        ++allocations;
    void *p = std::malloc(size ? size : 1);
    if (!p)
        std::abort();
    return p;
}

} // namespace

void *operator new(std::size_t size) { return Allocate(size); }
void *operator new[](std::size_t size) { return Allocate(size); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

using namespace traceTest;

namespace {

/// A host that answers like the sink's and allocates nothing.
class QuietHost : public Host {
public:
    uint64_t now = 0;
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        return Sink::Answer(now, sensor, result, confidence);
    }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float *, float) override {}
};

/// Runs ticks [first, last] and returns the allocations made inside the
/// feeds, ticks and captures.
size_t
RunTicks(Brain &brain, QuietHost &host, TraceRecorder &recorder, uint64_t first,
         uint64_t last, bool count)
{
    RunOptions o;
    allocations = 0;
    for (uint64_t t = first; t <= last; ++t) {
        counting = count;
        Sink::Feed(brain, t);
        traceTest::Run::Extra(brain, t, o);
        host.now = t;
        brain.Tick();
        traceTest::Run::Late(brain, t, o);
        recorder.CaptureFrame();
        counting = false;
    }
    return allocations;
}

} // namespace

int
main()
{
    // A small ring with short keyframe groups: over the counted ticks the
    // ring wraps and drops groups many times and takes many keyframes.
    for (const uint32_t interval : {1u, 16u, 60u}) {
        QuietHost quiet;
        TraceHost host(&quiet);
        std::string error;
        std::unique_ptr<Brain> brain = Brain::Create(Sink::Build(), &host, &error);
        CHECK(brain);
        TraceRecorder recorder;
        TraceOptions options;
        options.keyframeInterval = interval;
        options.ringBytes = 128 * 1024;
        CHECK(recorder.Attach(brain.get(), &host, options, &error));
        // The warm-up is as long as the counted run, so every buffer has
        // met its largest frame whatever the library's growth factor.
        RunTicks(*brain, quiet, recorder, 1, 3000, false);
        const size_t made = RunTicks(*brain, quiet, recorder, 3001, 6000, true);
        CHECK_MSG(made == 0, "interval %u: %zu allocation(s) while recording", interval,
                  made);
        CHECK(recorder.GetRingFirstTick() > 3000 && recorder.GetRingLastTick() == 6000);

        // The ring still saves and verifies.
        TraceMemoryOutput out;
        CHECK(recorder.SaveRing(&out, &error));
        TraceReader reader = OpenOrDie(out.bytes, Sink::Build());
        const VerifyReport report = VerifyTrace(reader, Sink::Build());
        CHECK_MSG(report.ok, "%s", report.first.message.c_str());
    }

    // Without a recorder the TraceHost only forwards: nothing either.
    {
        QuietHost quiet;
        TraceHost host(&quiet);
        std::string error;
        std::unique_ptr<Brain> brain = Brain::Create(Sink::Build(), &host, &error);
        TraceRecorder idle;
        RunTicks(*brain, quiet, idle, 1, 400, false);
        CHECK(RunTicks(*brain, quiet, idle, 401, 1000, true) == 0);
    }
    return Finish("brainTraceNoAlloc");
}
