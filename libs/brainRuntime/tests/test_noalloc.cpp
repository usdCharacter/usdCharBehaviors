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
    void EmitEvent(uint32_t, const Value *, size_t) override { ++calls; }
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
    for (uint64_t t = 401; t <= 3000; ++t) {
        Sink::Feed(*brain, t);
        host.now = t;
        counting = true;
        brain->Tick();
        counting = false;
    }
    CHECK_MSG(allocations == 0, "%d allocation(s) inside Tick", int(allocations));
    CHECK(host.calls > 3000);
    return Finish("brainRuntimeNoAlloc");
}
