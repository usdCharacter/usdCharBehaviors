/// The op registry under concurrent callers, from the first call of the
/// process on: every thread's first action is a lookup or a registration,
/// so the one-time registration of the built-in ops is raced too. Under
/// ThreadSanitizer this is the proof that the registry locks itself; in
/// any build it checks that nobody sees a half-built table.

#include "brainOps/ops.h"

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace brain;

namespace {

void
Kernel(const OpContext &, const Value *in, Value *out)
{
    out[0] = in[0];
}

} // namespace

int
main()
{
    const int kThreads = 8, kOpsPerThread = 50;
    std::atomic<bool> go{false};
    std::atomic<int> failures{0}, registered{0};
    std::vector<const OpInfo *> firstAdd(kThreads, nullptr);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            while (!go.load())
                std::this_thread::yield();
            // The first registry call of this thread, and for one of them
            // of the process.
            if (t % 2 == 0) {
                firstAdd[t] = FindOp("math.add");
            } else {
                OpInfo first;
                first.name = "math.add"; // a built-in: always taken
                first.outputCount = 1;
                first.kernel = Kernel;
                if (RegisterOp(first))
                    ++failures;
                firstAdd[t] = FindOp("math.add");
            }
            if (!firstAdd[t] || !FindOp("confident.float3"))
                ++failures;
            for (int k = 0; k < kOpsPerThread; ++k) {
                // Distinct names per thread, and one name they all want.
                const std::string own =
                    "thread" + std::to_string(t) + ".op" + std::to_string(k);
                OpInfo info;
                info.name = own.c_str();
                info.inputCount = 1;
                info.outputCount = 1;
                info.kernel = Kernel;
                if (!RegisterOp(info))
                    ++failures;
                const OpInfo *found = FindOp(own);
                if (!found || own != found->name || found->kernel != Kernel)
                    ++failures;
                info.name = "shared.op";
                if (RegisterOp(info))
                    ++registered;
                // Lookups and walks while the others register.
                const size_t count = GetOpCount();
                for (size_t i = 0; i < count; i += 7) {
                    const OpInfo *op = GetOp(i);
                    if (!op || !op->name || FindOp(op->name) != op)
                        ++failures;
                }
            }
        });
    }
    go.store(true);
    for (std::thread &thread : threads)
        thread.join();

    // One table: everyone saw the same built-in, the contested name went
    // to exactly one thread, and every registration is there.
    for (int t = 0; t < kThreads; ++t)
        if (firstAdd[t] != firstAdd[0])
            ++failures;
    if (registered.load() != 1)
        ++failures;
    size_t own = 0;
    const size_t count = GetOpCount();
    for (size_t i = 0; i < count; ++i)
        own += std::string(GetOp(i)->name).compare(0, 6, "thread") == 0;
    if (own != size_t(kThreads) * kOpsPerThread)
        ++failures;
    if (std::string(GetOp(0)->name) != "math.add")
        ++failures; // built-ins first, whoever got there first

    if (failures.load()) {
        std::fprintf(stderr, "brainOpsThreadsTest: %d check(s) failed\n",
                     failures.load());
        return 1;
    }
    std::printf("brainOpsThreadsTest: ok\n");
    return 0;
}
