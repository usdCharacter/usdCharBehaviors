#ifndef BRAIN_RIG_OPS_TESTS_RIG_OPS_TEST_SUPPORT_H
#define BRAIN_RIG_OPS_TESTS_RIG_OPS_TEST_SUPPORT_H

/// Shared by the brainRigOps tests: check macros. Header-only.

#include <cmath>
#include <cstdio>

namespace rigOpsTest {

inline int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++rigOpsTest::failures;                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                \
    do {                                                                     \
        const double _a = double(a), _b = double(b);                         \
        if (!(std::fabs(_a - _b) <= double(eps))) {                          \
            ++rigOpsTest::failures;                                          \
            std::printf("FAIL %s:%d: %s = %.17g, %s = %.17g\n", __FILE__,    \
                        __LINE__, #a, _a, #b, _b);                           \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (failures) {
        std::printf("%s: %d failure(s)\n", name, failures);
        return 1;
    }
    std::printf("%s: ok\n", name);
    return 0;
}

} // namespace rigOpsTest

#endif
