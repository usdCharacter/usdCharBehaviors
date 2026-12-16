#ifndef BRAIN_RIG_TESTS_RIG_TEST_SUPPORT_H
#define BRAIN_RIG_TESTS_RIG_TEST_SUPPORT_H

/// Shared by the brainRig tests: a check macro, file loading and small
/// program builders. Header-only.

#include "brainBinary/program.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace brainRigTest {

inline int failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            ++brainRigTest::failures;                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
        }                                                                      \
    } while (0)

/// Fails, printing \p text, unless it holds \p part.
inline bool
Contains(const std::string &text, const char *part)
{
    const bool found = text.find(part) != std::string::npos;
    if (!found)
        std::printf("  expected \"%s\" in: %s\n", part, text.c_str());
    return found;
}

inline bool
Near(double a, double b, double tolerance = 1e-4)
{
    return std::fabs(a - b) <= tolerance;
}

inline bool
LoadFile(const std::string &path, std::vector<uint8_t> *bytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::printf("cannot open %s\n", path.c_str());
        return false;
    }
    bytes->assign(std::istreambuf_iterator<char>(file),
                  std::istreambuf_iterator<char>());
    return true;
}

/// Adds a slot of \p type and a tap of rig op output \p opOutput into it;
/// returns the tap's index.
inline uint32_t
AddTap(brain::Program *program, uint32_t opOutput, brain::ValueType type,
       const std::string &label)
{
    brain::SlotDef slot;
    slot.type = type;
    slot.initial = brain::Value::Zero(type);
    slot.label = label + "Slot";
    program->slots.push_back(slot);
    brain::TapDef tap;
    tap.rigOpOutput = opOutput;
    tap.slot = uint32_t(program->slots.size() - 1);
    tap.label = label;
    program->taps.push_back(tap);
    return uint32_t(program->taps.size() - 1);
}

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

} // namespace brainRigTest

#endif
