// The entry point of the golden test's FMA variant. This file is built
// without -mfma, so it can ask the CPU first: the rest of the executable
// (the golden test and every library source) is compiled with FMA
// instructions allowed, and would not run on a CPU without them.
#include <cstdio>

int BrainE2EGoldenMain();

int
main()
{
    if (!__builtin_cpu_supports("fma")) {
        std::printf("brainE2EGoldenFma SKIPPED: this CPU has no FMA\n");
        return 77;
    }
    return BrainE2EGoldenMain();
}
