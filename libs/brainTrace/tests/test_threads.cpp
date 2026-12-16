/// The threading contract: after Open, a TraceReader's const methods may
/// be called from several threads at once. Four threads seek, step, query,
/// verify and resume over one reader while each records a brain of its
/// own. Run under ThreadSanitizer (-DUSDBRAIN_SANITIZE=thread) to check.

#include "traceTestUtil.h"

#include <thread>

using namespace traceTest;

int
main()
{
    RunOptions o;
    o.ticks = 400;
    o.trace.keyframeInterval = 25;
    Run run;
    CHECK(run.Go(o));
    const TraceReader reader = OpenOrDie(run.stream.bytes, run.program);

    std::vector<int> failures(4, 0);
    std::vector<std::vector<uint8_t>> recorded(4);
    std::vector<std::thread> threads;
    for (int k = 0; k < 4; ++k) {
        threads.emplace_back([&, k]() {
            int &bad = failures[size_t(k)];
            Rng rng(uint64_t(k) + 1);
            for (int n = 0; n < 200; ++n) {
                const uint64_t t = rng.Next() % 401;
                TraceState state;
                if (!reader.Seek(t, &state) || !SameState(state, run.observed[t]))
                    ++bad;
                if (reader.Step(&state) && !SameState(state, run.observed[t + 1]))
                    ++bad;
            }
            uint64_t changed = 0;
            bad += !reader.LastSlotChange(0, 300, &changed);
            bad += reader.FindStateEntries(0, 1).empty();
            bad += !VerifyTrace(reader, run.program).ok;
            MockHost mock;
            TraceHost host(&mock);
            std::string error;
            std::unique_ptr<Brain> brain = Brain::Create(run.program, &host, &error);
            bad += !reader.Resume(250, brain.get(), &host, &error);
            bad += Snap(*brain) != run.snapshots[250];
            // A recorder of its own on this thread.
            TraceRecorder recorder;
            TraceMemoryOutput out;
            bad += !recorder.Attach(brain.get(), &host, o.trace, &error);
            for (int n = 0; n < 100; ++n)
                recorder.Tick();
            bad += !recorder.SaveRing(&out, &error);
            recorded[size_t(k)] = out.bytes;
        });
    }
    for (std::thread &t : threads)
        t.join();
    for (int k = 0; k < 4; ++k)
        CHECK_MSG(failures[size_t(k)] == 0, "thread %d: %d failure(s)", k, failures[size_t(k)]);
    for (int k = 1; k < 4; ++k)
        CHECK(recorded[size_t(k)] == recorded[0]);
    return Finish("brainTraceThreads");
}
