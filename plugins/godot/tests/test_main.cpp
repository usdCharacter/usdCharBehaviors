#include "test_support.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>

namespace test {

int failures = 0;

namespace {

struct Suite {
    const char *name;
    SuiteFn fn;
};

Suite g_suites[32];
int g_suiteCount = 0;

std::atomic<bool> g_counting{false};
std::atomic<uint64_t> g_allocations{0};

} // namespace

SuiteRegistrar::SuiteRegistrar(const char *name, SuiteFn fn)
{
    if (g_suiteCount < 32)
        g_suites[g_suiteCount++] = {name, fn};
}

void
StartCountingAllocations()
{
    g_allocations = 0;
    g_counting = true;
}

uint64_t
StopCountingAllocations()
{
    g_counting = false;
    return g_allocations;
}

bool
Near(double a, double b, double tolerance)
{
    return std::fabs(a - b) <= tolerance;
}

std::vector<uint8_t>
LoadFixture(const std::string &name)
{
    const std::string path = std::string(USDBRAIN_GODOT_FIXTURE_DIR) + "/" + name;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::printf("missing fixture %s (run usdbrain_godot_make_fixtures)\n", path.c_str());
        return {};
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file),
                                std::istreambuf_iterator<char>());
}

} // namespace test

void *
operator new(std::size_t size)
{
    if (test::g_counting)
        ++test::g_allocations;
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void *
operator new[](std::size_t size)
{
    if (test::g_counting)
        ++test::g_allocations;
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

int
main(int argc, char **argv)
{
    if (brain_api_version() != BRAIN_C_API_VERSION) {
        std::printf("brain_c is API %u, the tests were compiled for %u\n",
                    unsigned(brain_api_version()), unsigned(BRAIN_C_API_VERSION));
        return 1;
    }
    int ran = 0;
    for (int i = 0; i < test::g_suiteCount; ++i) {
        if (argc > 1 && std::strcmp(argv[1], test::g_suites[i].name) != 0)
            continue;
        std::printf("== %s\n", test::g_suites[i].name);
        test::g_suites[i].fn();
        ++ran;
    }
    if (ran == 0) {
        std::printf("no suite named %s\n", argc > 1 ? argv[1] : "(none)");
        return 2;
    }
    std::printf("%d failure(s)\n", test::failures);
    return test::failures == 0 ? 0 : 1;
}
