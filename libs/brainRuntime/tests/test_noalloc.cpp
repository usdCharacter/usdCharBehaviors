/// Tick must not allocate once the instance is warm. This executable
/// replaces the global operator new with a counting one.

#include "testUtil.h"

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

using namespace brainTest;

namespace {

/// A host that answers and allocates nothing.
class QuietHost : public Host {
public:
    uint64_t now = 0;
    size_t calls = 0;
    bool SetRigInput(uint32_t, uint8_t, const void *) override { ++calls; return true; }
    bool ResetRigInput(uint32_t) override { ++calls; return true; }
    void CommitRigInputs() override { ++calls; }
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        ++calls;
        return Sink::Answer(now, sensor, result, confidence);
    }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override { ++calls; }
    void MoveCapsule(const float *, float) override { ++calls; }
};

} // namespace

int
main()
{
    QuietHost host;
    auto brain = Make(Sink::Build(), &host);
    // Warm-up: long enough for the script to have created its drag-only
    // target once (its storage is kept).
    for (uint64_t t = 1; t <= 400; ++t) {
        Sink::Feed(*brain, t);
        host.now = t;
        brain->Tick();
    }
    std::vector<uint8_t> earlier;
    for (uint64_t t = 401; t <= 3000; ++t) {
        Sink::Feed(*brain, t);
        host.now = t;
        counting = true;
        brain->Tick();
        counting = false;
        if (t == 2000)
            earlier = Snap(*brain);
    }
    CHECK_MSG(allocations == 0, "%d allocation(s) inside Tick", int(allocations));
    CHECK(host.calls > 3000);

    // The ticks after a rollback, the first of which also issues the rig
    // resets the Restore queued, allocate nothing either. (Restore itself
    // may.)
    for (int round = 0; round < 20; ++round) {
        CHECK(brain->Restore(earlier.data(), earlier.size()));
        for (uint64_t t = 2001; t <= 2040 + uint64_t(round) * 7; ++t) {
            Sink::Feed(*brain, t);
            host.now = t;
            counting = true;
            brain->Tick();
            counting = false;
        }
    }
    CHECK_MSG(allocations == 0, "%d allocation(s) inside Tick after a Restore",
              int(allocations));

    // The most transitions a tick can take, with windowed events opening
    // and closing: from the first tick on, nothing is allocated.
    Builder b;
    const uint32_t flip = b.Slot(Value::Bool(false));
    b.Write(W(b.Op("bool.not", {S(flip)})), flip);
    const uint32_t m = b.Machine(kNone, kMaxTransitionsPerTick);
    const uint32_t ping = b.State(m, "Ping"), pong = b.State(m, "Pong");
    b.Transition(ping, pong);
    b.Transition(pong, ping);
    const uint32_t inner = b.Machine(pong, kMaxTransitionsPerTick);
    const uint32_t tick = b.State(inner, "Tick"), tock = b.State(inner, "Tock");
    b.Transition(tick, tock);
    b.Transition(tock, tick, S(flip));
    b.OnExit(pong, b.Event(CB(true), EventEdge::Level, 3, {flip}));
    b.Event(S(flip), EventEdge::Rising, 5);
    b.OnEnter(tock, b.Layer(1, 3, 1, 0));
    QuietHost stormHost;
    auto storm = Make(b.Done(), &stormHost);
    size_t fired = 0;
    for (int t = 1; t <= 500; ++t) {
        counting = true;
        storm->Tick();
        counting = false;
        fired += storm->GetFiredTransitions().size();
    }
    CHECK_MSG(allocations == 0, "%d allocation(s) inside a tick of 64 transitions",
              int(allocations));
    CHECK(fired >= 500 * 64 && stormHost.calls > 300);
    return Finish("brainRuntimeNoAlloc");
}
