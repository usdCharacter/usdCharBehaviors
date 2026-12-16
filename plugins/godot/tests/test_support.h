#ifndef USDBRAIN_GODOT_TESTS_TEST_SUPPORT_H
#define USDBRAIN_GODOT_TESTS_TEST_SUPPORT_H

/// A minimal test harness: CHECK records a failure and goes on; each
/// suite is a function registered by name; main runs the one named on the
/// command line. Also the allocation counter and fixture loading.

#include "brain_c.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace test {

extern int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            ++::test::failures;                                                \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                      \
    } while (0)

#define CHECK_MSG(cond, ...)                                                   \
    do {                                                                       \
        if (!(cond)) {                                                         \
            ++::test::failures;                                                \
            std::printf("%s:%d: CHECK failed: %s: ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                          \
            std::printf("\n");                                                 \
        }                                                                      \
    } while (0)

using SuiteFn = void (*)();
struct SuiteRegistrar {
    SuiteRegistrar(const char *name, SuiteFn fn);
};
#define TEST_SUITE(name)                                                       \
    static void Suite_##name();                                                \
    static ::test::SuiteRegistrar registrar_##name(#name, &Suite_##name);      \
    static void Suite_##name()

/// Counts operator new calls while enabled (global replacement in
/// test_main.cpp).
void StartCountingAllocations();
uint64_t StopCountingAllocations();

bool Near(double a, double b, double tolerance = 1e-5);

/// The bytes of fixture \p name (from make_fixtures); empty when missing.
std::vector<uint8_t> LoadFixture(const std::string &name);

} // namespace test

#endif
