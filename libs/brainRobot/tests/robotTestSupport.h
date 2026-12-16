#ifndef BRAIN_ROBOT_TESTS_ROBOT_TEST_SUPPORT_H
#define BRAIN_ROBOT_TESTS_ROBOT_TEST_SUPPORT_H

/// Shared by the brainRobot tests: a check macro and a Program holding
/// one bridge and its Safety. Header-only.

#include "brainRobot/jointLoop.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace robotTest {

inline int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++robotTest::failures;                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (0)

#define CHECK_MSG(condition, ...)                                            \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++robotTest::failures;                                           \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #condition); \
            std::printf(__VA_ARGS__);                                        \
            std::printf("\n");                                               \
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

/// A program of \p joints joints read from rig inputs 0, 1, ..., with one
/// Safety (limits [-1, 1] on every joint unless \p limits is false) and
/// one bridge at 1 kHz; the brain ticks at \p tickRate.
inline brain::Program
RobotProgram(size_t joints, double tickRate = 50, bool limits = true)
{
    using namespace brain;
    Program p;
    p.tickRate = tickRate;
    SafetyDef s;
    s.maxVelocity = 2.0;
    s.maxTorque = 0;
    s.watchdog = 0.1;
    s.onTrip = OnTrip::HoldPose;
    s.label = "safety";
    if (limits) {
        s.lowerLimits.assign(joints, -1.0);
        s.upperLimits.assign(joints, 1.0);
    }
    p.safeties.push_back(s);
    HardwareBridgeDef b;
    b.kind = BridgeKind::Custom;
    b.safety = 0;
    b.rate = 1000;
    b.label = "bridge";
    for (size_t j = 0; j < joints; ++j) {
        BridgeJointDef joint;
        joint.source = JointSource::RigInput;
        joint.index = uint32_t(j);
        joint.hardwareJoint = "joint" + std::to_string(j);
        b.joints.push_back(joint);
    }
    p.bridges.push_back(b);
    return p;
}

inline std::unique_ptr<brain::JointLoop>
MakeLoop(const brain::Program &program)
{
    std::string error;
    auto loop = brain::JointLoop::Create(program, 0, &error);
    if (!loop)
        std::printf("JointLoop::Create: %s\n", error.c_str());
    return loop;
}

/// Command arrays for \p n joints and the JointCommands over them.
struct Out {
    std::vector<double> position, velocity, effort;
    std::vector<brain::JointMode> mode;

    explicit Out(size_t n)
        : position(n, -99), velocity(n, -99), effort(n, -99),
          mode(n, brain::JointMode::ZeroTorque)
    {
    }
    brain::JointCommands
    Commands()
    {
        brain::JointCommands c;
        c.position = position.data();
        c.velocity = velocity.data();
        c.effort = effort.data();
        c.mode = mode.data();
        return c;
    }
};

} // namespace robotTest

#endif
