// JointLoop: interpolation between brain targets, joint limits, the
// velocity and torque caps, the watchdog, the latching e-stop, the trip
// behaviours and the reset rules, each against values worked out here,
// then a fixed-seed fuzz of the two invariants nothing may break: no
// position command outside the limits, none faster than the cap.
#include "robotTestSupport.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

using namespace brain;
using robotTest::MakeLoop;
using robotTest::Out;
using robotTest::RobotProgram;

// Counts heap allocations while `counting` is set, for the no-allocation
// check. Left out under the sanitizers, which replace operator new.
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define ROBOT_TEST_NO_COUNTING 1
#endif
#endif
#else
#define ROBOT_TEST_NO_COUNTING 1
#endif

static std::atomic<bool> counting{false};
static std::atomic<size_t> allocations{0};

#ifndef ROBOT_TEST_NO_COUNTING
#if defined(__GNUC__)
#define ROBOT_TEST_NOINLINE __attribute__((noinline))
#else
#define ROBOT_TEST_NOINLINE
#endif

// Out of line, so the compiler does not pair a new with the free behind a
// delete and warn about it.
ROBOT_TEST_NOINLINE static void *
CountedAlloc(size_t size)
{
    if (counting)
        ++allocations;
    return std::malloc(size ? size : 1);
}

ROBOT_TEST_NOINLINE static void
CountedFree(void *p)
{
    std::free(p);
}

void *
operator new(size_t size)
{
    if (void *p = CountedAlloc(size))
        return p;
    throw std::bad_alloc();
}

void *
operator new[](size_t size)
{
    return operator new(size);
}

void
operator delete(void *p) noexcept
{
    CountedFree(p);
}

void
operator delete[](void *p) noexcept
{
    CountedFree(p);
}

void
operator delete(void *p, size_t) noexcept
{
    CountedFree(p);
}

void
operator delete[](void *p, size_t) noexcept
{
    CountedFree(p);
}
#endif

namespace {

const double kInf = std::numeric_limits<double>::infinity();
const double kNaN = std::numeric_limits<double>::quiet_NaN();

JointFeedback
At(const std::vector<double> &position)
{
    JointFeedback f;
    f.position = position.data();
    return f;
}

void
TestCreate()
{
    Program p = RobotProgram(3);
    std::string error;
    auto loop = JointLoop::Create(p, 0, &error);
    CHECK(loop && error.empty());
    CHECK(loop->GetJointCount() == 3 && loop->GetRate() == 1000);
    CHECK(loop->GetTargetPeriod() == 1.0 / 50);
    CHECK(loop->GetLowerLimit(1) == -1 && loop->GetUpperLimit(2) == 1);
    CHECK(loop->GetMaxVelocity() == 2 && loop->GetMaxTorque() == 0 &&
          loop->GetWatchdog() == 0.1 && loop->GetOnTrip() == OnTrip::HoldPose);
    CHECK(!loop->IsTripped() && !loop->HasTarget() && !loop->IsEStopRequested());

    CHECK(!JointLoop::Create(p, 1, &error));
    CHECK(error.find("no bridge 1") != std::string::npos);
    CHECK(!JointLoop::Create(p, 0xffffffffu, nullptr));
    // A bridge without a Safety is not a program at all.
    Program bare = p;
    bare.bridges[0].safety = kNone;
    CHECK(!JointLoop::Create(bare, 0, &error));
    CHECK(error.find("names no safety") != std::string::npos);
    // Without limits the range is everything.
    auto free = MakeLoop(RobotProgram(2, 50, false));
    CHECK(free->GetLowerLimit(0) == -kInf && free->GetUpperLimit(1) == kInf);
    // Safety's estop starts the loop latched.
    Program stopped = p;
    stopped.safeties[0].estop = true;
    auto latched = MakeLoop(stopped);
    CHECK(latched->GetTrip() == TripReason::EStop && latched->IsEStopRequested());
}

/// 50 Hz brain, 1 kHz inner loop: 20 inner steps per target, each a
/// twentieth of the way, under no cap.
void
TestInterpolation()
{
    Program p = RobotProgram(2);
    p.safeties[0].maxVelocity = 1000; // out of the way
    auto loop = MakeLoop(p);
    Out out(2);
    const std::vector<double> start = {0.0, 0.5};
    const double dt = 0.001;

    // Before any target: hold where the first Step measured the joints.
    CHECK(loop->Step(dt, At(start), out.Commands(), 2) == TripReason::None);
    CHECK(out.position == start && out.velocity == std::vector<double>({0, 0}));
    CHECK(out.mode[0] == JointMode::Hold && out.effort[1] == 0);
    for (int k = 0; k < 500; ++k) // and no watchdog before a first target
        CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 2) == TripReason::None);
    CHECK(out.position == start);

    const double target[] = {0.2, -0.5};
    CHECK(loop->PublishTargets(7, target, 2));
    for (int k = 1; k <= 20; ++k) {
        CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 2) == TripReason::None);
        // elapsed = k * dt of a 0.02 s period.
        const double a = k < 20 ? (k * dt) / 0.02 : 1.0;
        CHECK_MSG(std::fabs(out.position[0] - 0.2 * a) < 1e-12, "k %d: %.17g", k,
                  out.position[0]);
        CHECK(std::fabs(out.position[1] - (0.5 - 1.0 * a)) < 1e-12);
        CHECK(out.mode[0] == JointMode::Position);
        CHECK(std::fabs(out.velocity[0] - 0.2 / 0.02) < 1e-6);
        CHECK(std::fabs(out.velocity[1] + 1.0 / 0.02) < 1e-6);
    }
    CHECK(loop->HasTarget() && loop->GetTargetTick() == 7 &&
          loop->GetTarget(1) == -0.5);
    // Exactly on the target once it is due, and it stays.
    CHECK(out.position[0] == 0.2 && out.position[1] == -0.5);
    CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 2) == TripReason::None);
    CHECK(out.position[0] == 0.2 && out.velocity[0] == 0);
    CHECK(loop->GetCommandedPosition(0) == 0.2);

    // A target arriving in the middle of a segment: interpolation starts
    // over from where the command stands.
    const double next[] = {0.4, -0.5};
    CHECK(loop->PublishTargets(8, next, 2));
    for (int k = 0; k < 10; ++k)
        loop->Step(dt, JointFeedback(), out.Commands(), 2);
    CHECK(std::fabs(out.position[0] - 0.3) < 1e-12);
    const double back[] = {0.0, -0.5};
    CHECK(loop->PublishTargets(9, back, 2));
    loop->Step(dt, JointFeedback(), out.Commands(), 2);
    CHECK(std::fabs(out.position[0] - (0.3 - 0.3 * 0.05)) < 1e-12);

    // A tick rate the inner rate does not divide: 60 Hz against steps of
    // 0.7 ms. The 24th step is at 16.8 ms, past the 16.67 ms period.
    Program q = RobotProgram(1, 60);
    q.safeties[0].maxVelocity = 1000;
    auto odd = MakeLoop(q);
    Out one(1);
    const std::vector<double> zero = {0.0};
    odd->Step(0.0007, At(zero), one.Commands(), 1);
    const double half[] = {0.5};
    CHECK(odd->PublishTargets(1, half, 1));
    double elapsed = 0;
    for (int k = 1; k <= 30; ++k) {
        odd->Step(0.0007, JointFeedback(), one.Commands(), 1);
        elapsed += 0.0007;
        const double a = elapsed >= 1.0 / 60 ? 1.0 : elapsed / (1.0 / 60);
        CHECK_MSG(std::fabs(one.position[0] - 0.5 * a) < 1e-12, "k %d", k);
        if (k == 23)
            CHECK(one.position[0] < 0.5);
        if (k >= 24)
            CHECK(one.position[0] == 0.5);
    }
}

void
TestLimitsAndVelocity()
{
    auto loop = MakeLoop(RobotProgram(2)); // limits [-1, 1], 2 rad/s
    Out out(2);
    const std::vector<double> start = {0.0, 0.9};
    const double dt = 0.001;
    loop->Step(dt, At(start), out.Commands(), 2);
    // Far outside the limits, and much faster than the cap allows.
    const double target[] = {-50.0, 7.0};
    CHECK(loop->PublishTargets(1, target, 2));
    double previous[2] = {0.0, 0.9};
    for (int k = 0; k < 2000; ++k) {
        if (k % 20 == 0)
            CHECK(loop->PublishTargets(uint64_t(k), target, 2));
        CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 2) == TripReason::None);
        for (int j = 0; j < 2; ++j) {
            CHECK(out.position[j] >= -1.0 && out.position[j] <= 1.0);
            CHECK(std::fabs(out.position[j] - previous[j]) <= 2.0 * dt * (1 + 1e-12));
            CHECK(std::fabs(out.velocity[j]) <= 2.0);
            previous[j] = out.position[j];
        }
        // Joint 0 runs at the cap, 2 mm per step, until it reaches -1
        // after 500 steps. The set point outruns the cap from the second
        // step of a segment on; the first few steps of the run are slower.
        if (k >= 5 && k < 495)
            CHECK(std::fabs(out.velocity[0] + 2.0) < 1e-9);
    }
    CHECK(out.position[0] == -1.0 && out.position[1] == 1.0);
    CHECK(out.velocity[0] == 0 && out.velocity[1] == 0);

    // A robot switched on outside its limits is brought in at the capped
    // speed, never jumped, and never moved further out.
    auto outside = MakeLoop(RobotProgram(1));
    Out one(1);
    const std::vector<double> beyond = {1.5};
    outside->Step(dt, At(beyond), one.Commands(), 1);
    CHECK(one.position[0] == 1.5 && one.mode[0] == JointMode::Hold);
    const double further[] = {3.0};
    double last = 1.5;
    for (int k = 0; k < 400; ++k) {
        if (k % 20 == 0)
            CHECK(outside->PublishTargets(uint64_t(k), further, 1));
        outside->Step(dt, JointFeedback(), one.Commands(), 1);
        CHECK(one.position[0] <= last && last - one.position[0] <= 2.0 * dt * (1 + 1e-12));
        last = one.position[0];
    }
    CHECK(last == 1.0);
}

void
TestPublishRefusals()
{
    auto loop = MakeLoop(RobotProgram(2));
    const double good[] = {0.1, 0.2};
    CHECK(!loop->PublishTargets(1, good, 1));
    CHECK(!loop->PublishTargets(1, good, 3));
    CHECK(!loop->PublishTargets(1, nullptr, 2));
    for (double bad : {kNaN, kInf, -kInf}) {
        const double targets[] = {0.1, bad};
        CHECK(!loop->PublishTargets(1, targets, 2));
    }
    // Nothing was published: the loop still waits.
    Out out(2);
    const std::vector<double> start = {0, 0};
    loop->Step(0.001, At(start), out.Commands(), 2);
    CHECK(!loop->HasTarget());
    CHECK(loop->PublishTargets(1, good, 2));
    loop->Step(0.001, JointFeedback(), out.Commands(), 2);
    CHECK(loop->HasTarget() && loop->GetTarget(1) == 0.2);
}

/// The watchdog counts the dt of the Steps since a target was taken.
void
TestWatchdog()
{
    Program p = RobotProgram(1);
    // Between 50 and 51 steps of 1 ms, so that the rounding of the summed
    // steps does not decide the count.
    p.safeties[0].watchdog = 0.0505;
    for (const OnTrip onTrip : {OnTrip::HoldPose, OnTrip::Damp, OnTrip::ZeroTorque}) {
        p.safeties[0].onTrip = onTrip;
        auto loop = MakeLoop(p);
        Out out(1);
        const std::vector<double> start = {0.0};
        const double dt = 0.001;
        loop->Step(dt, At(start), out.Commands(), 1);
        const double target[] = {0.5};
        CHECK(loop->PublishTargets(1, target, 1));
        // The step that takes the target is at 0; the 50th after it is
        // at 0.05 s, not yet over 0.0505; the 51st trips.
        int steps = 0;
        TripReason trip = TripReason::None;
        while (trip == TripReason::None && steps < 1000) {
            trip = loop->Step(dt, JointFeedback(), out.Commands(), 1);
            ++steps;
        }
        CHECK_MSG(steps == 52, "%d steps", steps);
        CHECK(trip == TripReason::Watchdog && loop->GetTrip() == TripReason::Watchdog);
        // 51 steps moved the command 51 * 2 mm towards 0.5 before the
        // trip; the tripping step itself moves nothing.
        const double held = 51 * 2.0 * dt;
        CHECK(std::fabs(loop->GetCommandedPosition(0) - held) < 1e-12);
        CHECK(out.velocity[0] == 0 && out.effort[0] == 0);
        const std::vector<double> drifted = {0.07};
        switch (onTrip) {
        case OnTrip::HoldPose:
            CHECK(out.mode[0] == JointMode::Hold);
            CHECK(std::fabs(out.position[0] - held) < 1e-12);
            // Held there whatever is measured.
            loop->Step(dt, At(drifted), out.Commands(), 1);
            CHECK(std::fabs(out.position[0] - held) < 1e-12);
            break;
        case OnTrip::Damp:
            CHECK(out.mode[0] == JointMode::Damp);
            loop->Step(dt, At(drifted), out.Commands(), 1);
            CHECK(out.mode[0] == JointMode::Damp && out.position[0] == 0.07 &&
                  out.velocity[0] == 0);
            break;
        case OnTrip::ZeroTorque:
            CHECK(out.mode[0] == JointMode::ZeroTorque);
            loop->Step(dt, At(drifted), out.Commands(), 1);
            CHECK(out.mode[0] == JointMode::ZeroTorque && out.effort[0] == 0 &&
                  out.position[0] == 0.07);
            break;
        }

        // Latched: steps and even new targets do not end it.
        for (int k = 0; k < 100; ++k)
            CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) ==
                  TripReason::Watchdog);
        // Reset needs the brain back: a target published after the trip.
        CHECK(!loop->Reset(At(drifted), 1));
        CHECK(loop->PublishTargets(2, target, 1));
        CHECK(!loop->Reset(JointFeedback(), 1)); // and a measured position
        CHECK(!loop->Reset(At(drifted), 2));     // of every joint
        const std::vector<double> bad = {kNaN};
        CHECK(!loop->Reset(At(bad), 1));
        CHECK(loop->IsTripped());
        CHECK(loop->Reset(At(drifted), 1));
        CHECK(!loop->IsTripped() && loop->GetTargetTick() == 2);
        CHECK(!loop->Reset(At(drifted), 1)); // nothing to reset
        // It resumes from where the robot is, under the cap.
        CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::None);
        CHECK(out.mode[0] == JointMode::Position);
        CHECK(out.position[0] > 0.07 && out.position[0] <= 0.07 + 2.0 * dt * (1 + 1e-12));
        // And the watchdog is armed again from the reset.
        steps = 1;
        while (loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::None &&
               steps < 1000)
            ++steps;
        // One step was made above; 49 more pass and the 51st trips.
        CHECK_MSG(steps == 50, "%d steps after the reset", steps);
    }
    // Targets that keep coming keep it alive, at any spacing under the
    // watchdog, with steps of uneven length.
    auto alive = MakeLoop(p);
    Out out(1);
    const std::vector<double> start = {0.0};
    alive->Step(0.001, At(start), out.Commands(), 1);
    const double target[] = {0.1};
    for (int k = 0; k < 5000; ++k) {
        if (k % 37 == 0)
            CHECK(alive->PublishTargets(uint64_t(k), target, 1));
        CHECK(alive->Step(k % 2 ? 0.0013 : 0.0007, JointFeedback(), out.Commands(), 1) ==
              TripReason::None);
    }
}

void
TestEStop()
{
    auto loop = MakeLoop(RobotProgram(1));
    Out out(1);
    const std::vector<double> start = {0.25};
    const double dt = 0.001;
    const double target[] = {0.5};
    loop->Step(dt, At(start), out.Commands(), 1);
    CHECK(loop->PublishTargets(1, target, 1));
    for (int k = 0; k < 10; ++k)
        loop->Step(dt, JointFeedback(), out.Commands(), 1);
    const double before = out.position[0];
    loop->SetEStop(true);
    CHECK(loop->IsEStopRequested() && !loop->IsTripped()); // at the next Step
    CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::EStop);
    CHECK(out.mode[0] == JointMode::Hold && out.position[0] == before &&
          out.velocity[0] == 0);
    // Latched: withdrawing the request does not end the trip.
    loop->SetEStop(false);
    CHECK(loop->PublishTargets(2, target, 1));
    CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::EStop);
    // Reset is refused while the request stands, and passes without it.
    loop->SetEStop(true);
    CHECK(!loop->Reset(At(start), 1));
    loop->SetEStop(false);
    // The request is still pending for the next Step (TestEStopPulse).
    CHECK(!loop->Reset(At(start), 1));
    CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::EStop);
    CHECK(loop->Reset(At(start), 1));
    CHECK(loop->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::None);
    CHECK(out.mode[0] == JointMode::Position);

    // A loop that starts latched (Safety estop) is reset the same way.
    Program p = RobotProgram(1);
    p.safeties[0].estop = true;
    auto latched = MakeLoop(p);
    CHECK(latched->Step(dt, At(start), out.Commands(), 1) == TripReason::EStop);
    CHECK(out.mode[0] == JointMode::Hold && out.position[0] == 0.25);
    latched->SetEStop(false);
    CHECK(!latched->Reset(At(start), 1)); // no target yet
    CHECK(latched->PublishTargets(1, target, 1));
    CHECK(latched->Reset(At(start), 1));
    CHECK(latched->Step(dt, JointFeedback(), out.Commands(), 1) == TripReason::None);
}

bool
Gravity(void *ctx, size_t count, const double *position, const double *,
        const JointFeedback &, double *effort)
{
    const double scale = *static_cast<const double *>(ctx);
    if (scale < 0)
        return false;
    for (size_t j = 0; j < count; ++j)
        effort[j] = scale * position[j];
    return true;
}

void
TestTorqueAndDynamics()
{
    Program p = RobotProgram(2);
    p.safeties[0].maxTorque = 10;
    auto loop = MakeLoop(p);
    Out out(2);
    const std::vector<double> start = {0.5, -0.5};
    std::vector<double> effort = {9.9, -10.0};
    JointFeedback f = At(start);
    f.effort = effort.data();
    const double dt = 0.001;
    const double target[] = {0.5, -0.5};
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::None);
    CHECK(loop->PublishTargets(1, target, 2));
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::None); // at the cap
    // The dynamics hook: feed-forward effort, clamped to the cap.
    double scale = 4;
    loop->SetDynamics(Gravity, &scale);
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::None);
    CHECK(out.effort[0] == 2.0 && out.effort[1] == -2.0);
    scale = 100;
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::None);
    CHECK(out.effort[0] == 10.0 && out.effort[1] == -10.0);
    // A measured effort over the cap trips.
    effort[1] = -10.001;
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::Torque);
    CHECK(out.mode[0] == JointMode::Hold && out.effort[0] == 0);
    // Reset is refused while the effort is still over it.
    CHECK(loop->PublishTargets(2, target, 2));
    CHECK(!loop->Reset(f, 2));
    effort[1] = 3;
    CHECK(loop->Reset(f, 2));
    // The hook refusing a command trips, and so does a non-finite effort.
    scale = -1;
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::Dynamics);
    CHECK(out.mode[1] == JointMode::Hold && out.effort[1] == 0);
    CHECK(loop->PublishTargets(3, target, 2));
    CHECK(loop->Reset(f, 2));
    scale = kInf;
    CHECK(loop->Step(dt, f, out.Commands(), 2) == TripReason::Dynamics);
    // Without a cap the hook's effort passes as it is.
    auto uncapped = MakeLoop(RobotProgram(2));
    scale = 100;
    uncapped->SetDynamics(Gravity, &scale);
    uncapped->Step(dt, f, out.Commands(), 2);
    CHECK(uncapped->PublishTargets(1, target, 2));
    uncapped->Step(dt, f, out.Commands(), 2);
    CHECK(out.effort[0] == 50.0);
    uncapped->SetDynamics(nullptr, nullptr);
    uncapped->Step(dt, f, out.Commands(), 2);
    CHECK(out.effort[0] == 0);
}

void
TestBadInput()
{
    const std::vector<double> start = {0.0};
    const double target[] = {0.1};
    // No measured position on the first step.
    {
        auto loop = MakeLoop(RobotProgram(1));
        Out out(1);
        CHECK(loop->Step(0.001, JointFeedback(), out.Commands(), 1) ==
              TripReason::BadInput);
    }
    // A dt that is not a step.
    for (double dt : {0.0, -0.001, kNaN, kInf}) {
        auto loop = MakeLoop(RobotProgram(1));
        Out out(1);
        CHECK(loop->Step(dt, At(start), out.Commands(), 1) == TripReason::BadInput);
        CHECK(out.mode[0] == JointMode::Hold && out.position[0] == 0);
    }
    // A measurement that is not finite.
    {
        auto loop = MakeLoop(RobotProgram(1));
        Out out(1);
        loop->Step(0.001, At(start), out.Commands(), 1);
        const std::vector<double> bad = {kNaN};
        JointFeedback f;
        f.velocity = bad.data();
        CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::BadInput);
    }
    // A wrong count or missing command arrays: tripped, nothing written.
    {
        auto loop = MakeLoop(RobotProgram(1));
        Out out(2);
        CHECK(loop->Step(0.001, At(start), out.Commands(), 2) == TripReason::BadInput);
        CHECK(out.position[0] == -99 && out.mode[1] == JointMode::ZeroTorque);
        auto other = MakeLoop(RobotProgram(1));
        JointCommands none;
        CHECK(other->Step(0.001, At(start), none, 1) == TripReason::BadInput);
        // The first reason stays through later ones.
        other->SetEStop(true);
        Out one(1);
        CHECK(other->Step(0.001, At(start), one.Commands(), 1) == TripReason::BadInput);
        other->SetEStop(false);
        CHECK(other->PublishTargets(1, target, 1));
        CHECK(other->Reset(At(start), 1));
        CHECK(other->Step(0.001, JointFeedback(), one.Commands(), 1) == TripReason::None);
    }
}

/// The same calls give the same commands, bit for bit.
void
TestDeterminism()
{
    std::vector<double> runs[2];
    for (std::vector<double> &run : runs) {
        auto loop = MakeLoop(RobotProgram(3, 60));
        Out out(3);
        const std::vector<double> start = {0.1, -0.2, 0.3};
        uint64_t s = 12345;
        const auto next = [&s]() {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            return double(s % 2001) / 1000.0 - 1.0;
        };
        loop->Step(0.001, At(start), out.Commands(), 3);
        for (int k = 0; k < 4000; ++k) {
            if (k % 17 == 0) {
                const double target[] = {next(), next(), next()};
                loop->PublishTargets(uint64_t(k), target, 3);
            }
            loop->Step(0.0009 + 0.0002 * (k % 3), JointFeedback(), out.Commands(), 3);
            run.insert(run.end(), out.position.begin(), out.position.end());
            run.insert(run.end(), out.velocity.begin(), out.velocity.end());
        }
    }
    CHECK(runs[0].size() == runs[1].size() &&
          std::memcmp(runs[0].data(), runs[1].data(),
                      runs[0].size() * sizeof(double)) == 0);
}

/// Fixed-seed fuzz. Whatever is published, measured, stepped, stopped and
/// reset: a position command is inside the limits, consecutive ones are
/// no further apart than the cap allows, a velocity command is no larger
/// than the cap, a tripped loop commands what its onTrip says, and the
/// only way out of a trip is a Reset that returned true.
void
TestFuzz()
{
    uint64_t s = 0x9e3779b97f4a7c15ull;
    const auto next = [&s]() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    };
    const auto unit = [&]() { return double(next() % 2000001) / 1000000.0 - 1.0; };
    size_t positionSteps = 0, trips = 0, resets = 0;
    for (int round = 0; round < 60; ++round) {
        const size_t n = 1 + next() % 5;
        Program p = RobotProgram(n, 20 + double(next() % 80), round % 4 != 3);
        SafetyDef &safety = p.safeties[0];
        safety.maxVelocity = 0.05 + double(next() % 400) / 100;
        safety.maxTorque = round % 3 == 0 ? 5.0 : 0.0;
        safety.watchdog = 0.01 + double(next() % 100) / 1000;
        safety.onTrip = OnTrip(round % 3);
        const bool limited = !safety.lowerLimits.empty();
        for (size_t j = 0; j < safety.lowerLimits.size(); ++j) {
            safety.lowerLimits[j] = -0.2 - double(next() % 300) / 100;
            safety.upperLimits[j] = 0.2 + double(next() % 300) / 100;
        }
        auto loop = MakeLoop(p);
        CHECK(loop);
        if (!loop)
            return;
        Out out(n);
        std::vector<double> measured(n), effort(n), target(n), previous(n);
        for (size_t j = 0; j < n; ++j)
            measured[j] = 0.15 * unit(); // inside every limit
        JointFeedback f;
        f.position = measured.data();
        f.effort = effort.data();
        bool havePrevious = false;
        TripReason trip = TripReason::None;
        for (int k = 0; k < 6000; ++k) {
            // The brain: mostly regular, sometimes silent, sometimes wild.
            const uint64_t r = next();
            if (r % 23 == 0 || (r % 997 < 30)) {
                const double scale = r % 7 == 0 ? 1e6 : r % 5 == 0 ? 50 : 1.5;
                for (size_t j = 0; j < n; ++j)
                    target[j] = scale * unit();
                if (r % 211 == 0)
                    target[0] = std::numeric_limits<double>::quiet_NaN();
                const bool published = loop->PublishTargets(uint64_t(k), target.data(), n);
                CHECK(published == std::isfinite(target[0]));
            }
            // The hardware: efforts, the odd spike, an e-stop now and then.
            for (size_t j = 0; j < n; ++j)
                effort[j] = (next() % 5003 == 0 ? 8.0 : 4.0) * unit();
            if (next() % 3001 == 0)
                loop->SetEStop(true);
            const double dt = next() % 401 == 0 ? 0.0
                                                : 0.0002 + double(next() % 300) / 100000;
            const TripReason before = trip;
            trip = loop->Step(dt, f, out.Commands(), n);
            CHECK(trip == loop->GetTrip());
            // A trip never ends by itself.
            if (before != TripReason::None)
                CHECK(trip == before);
            if (trip == TripReason::None) {
                for (size_t j = 0; j < n; ++j) {
                    CHECK(out.mode[j] == JointMode::Position ||
                          out.mode[j] == JointMode::Hold);
                    if (limited)
                        CHECK_MSG(out.position[j] >= safety.lowerLimits[j] &&
                                      out.position[j] <= safety.upperLimits[j],
                                  "round %d step %d joint %zu: %.17g", round, k, j,
                                  out.position[j]);
                    CHECK(std::fabs(out.velocity[j]) <= safety.maxVelocity);
                    if (havePrevious)
                        CHECK_MSG(std::fabs(out.position[j] - previous[j]) <=
                                      safety.maxVelocity * dt * (1 + 1e-9) + 1e-15,
                                  "round %d step %d joint %zu moved %.17g in %.6g s",
                                  round, k, j, out.position[j] - previous[j], dt);
                    CHECK(out.effort[j] == 0);
                    previous[j] = out.position[j];
                }
                havePrevious = true;
                ++positionSteps;
                // The robot follows its command.
                for (size_t j = 0; j < n; ++j)
                    measured[j] = out.position[j];
            } else {
                if (before == TripReason::None)
                    ++trips;
                for (size_t j = 0; j < n; ++j) {
                    CHECK(out.velocity[j] == 0 && out.effort[j] == 0);
                    CHECK(out.mode[j] == (safety.onTrip == OnTrip::HoldPose
                                              ? JointMode::Hold
                                              : safety.onTrip == OnTrip::Damp
                                                    ? JointMode::Damp
                                                    : JointMode::ZeroTorque));
                    // Held where the last command was: inside the limits.
                    if (limited)
                        CHECK(out.position[j] >= safety.lowerLimits[j] &&
                              out.position[j] <= safety.upperLimits[j]);
                }
                // The operator, now and then.
                if (next() % 50 == 0) {
                    loop->SetEStop(false);
                    for (size_t j = 0; j < n; ++j)
                        target[j] = unit();
                    loop->PublishTargets(uint64_t(k), target.data(), n);
                    const bool overTorque = [&]() {
                        for (size_t j = 0; j < n; ++j)
                            if (safety.maxTorque > 0 &&
                                std::fabs(effort[j]) > safety.maxTorque)
                                return true;
                        return false;
                    }();
                    const bool reset = loop->Reset(f, n);
                    CHECK(reset == !overTorque);
                    if (reset) {
                        ++resets;
                        trip = TripReason::None;
                        // It resumes from the measured positions.
                        for (size_t j = 0; j < n; ++j)
                            previous[j] = measured[j];
                    }
                }
            }
        }
    }
    // The fuzz reached all of it.
    CHECK(positionSteps > 100000 && trips > 100 && resets > 50);
}

/// An e-stop requested and withdrawn between two Steps still trips: the
/// request is never lost to the withdrawal. Reset refuses while such a
/// request has not been stepped over.
void
TestEStopPulse()
{
    auto loop = MakeLoop(RobotProgram(1));
    Out out(1);
    double measured = 0.1;
    JointFeedback f;
    f.position = &measured;
    const double target = 0.2;
    CHECK(loop->PublishTargets(1, &target, 1));
    CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::None);
    loop->SetEStop(true);
    loop->SetEStop(false);
    CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::EStop);
    // Tripped by something else, a pulse arrives: Reset waits for a Step.
    CHECK(loop->PublishTargets(2, &target, 1));
    CHECK(loop->Reset(f, 1));
    CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::None);
    loop->SetEStop(true);
    loop->SetEStop(false);
    CHECK(loop->PublishTargets(3, &target, 1));
    CHECK(!loop->Reset(f, 1));
    CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::EStop);
    CHECK(loop->PublishTargets(4, &target, 1));
    CHECK(loop->Reset(f, 1));
    CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::None);
}

/// A loop tripped before it ever measured a finite position has nothing
/// to hold: it commands NaN ("no position"), never 0, which a position
/// drive would jump to. A first Step with finite positions but a bad
/// velocity or effort starts from those positions and holds them.
void
TestTripBeforeKnownPose()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (int onTrip = 0; onTrip < 3; ++onTrip) {
        Program p = RobotProgram(2);
        p.safeties[0].onTrip = OnTrip(onTrip);
        auto loop = MakeLoop(p);
        Out out(2);
        double measured[2] = {0.8, nan};
        JointFeedback f;
        f.position = measured;
        CHECK(loop->Step(0.001, f, out.Commands(), 2) == TripReason::BadInput);
        for (int j = 0; j < 2; ++j)
            CHECK_MSG(std::isnan(out.position[j]), "onTrip %d joint %d: %g",
                      onTrip, j, out.position[j]);
        f.position = nullptr;
        loop->Step(0.001, f, out.Commands(), 2);
        CHECK(std::isnan(out.position[0]) && std::isnan(out.position[1]));
    }
    {
        auto loop = MakeLoop(RobotProgram(1));
        Out out(1);
        double measured = 0.8, effort = nan;
        JointFeedback f;
        f.position = &measured;
        f.effort = &effort;
        CHECK(loop->Step(0.001, f, out.Commands(), 1) == TripReason::BadInput);
        CHECK(out.mode[0] == JointMode::Hold && out.position[0] == 0.8);
    }
}

/// Spans beyond the double range: no NaN or infinite command, and the
/// cap holds to the last bit far from 0.
void
TestExtremeValues()
{
    {
        // tickRate 1e-300: elapsed / period underflows to 0 while
        // target - from overflows; the old form gave inf * 0 = NaN.
        Program p = RobotProgram(1, 1e-300, false);
        p.safeties[0].maxVelocity = 1e300;
        p.safeties[0].watchdog = 1e300;
        auto loop = MakeLoop(p);
        Out out(1);
        double measured = -1.7e308;
        JointFeedback f;
        f.position = &measured;
        loop->Step(0.001, f, out.Commands(), 1);
        const double target = 1.7e308;
        CHECK(loop->PublishTargets(1, &target, 1));
        CHECK(loop->Step(1e-320, f, out.Commands(), 1) == TripReason::None);
        CHECK_MSG(std::isfinite(out.position[0]) && std::isfinite(out.velocity[0]),
                  "position %g velocity %g", out.position[0], out.velocity[0]);
    }
    {
        // An unlimited joint far from 0: last + step rounds; the step
        // stays within maxVelocity * dt all the same.
        Program p = RobotProgram(1, 50, false);
        p.safeties[0].maxVelocity = 0.6;
        auto loop = MakeLoop(p);
        Out out(1);
        double measured = 987654.321;
        JointFeedback f;
        f.position = &measured;
        loop->Step(0.001, f, out.Commands(), 1);
        const double target = -1e6;
        CHECK(loop->PublishTargets(1, &target, 1));
        double previous = measured;
        for (int k = 0; k < 200; ++k) {
            loop->Step(0.001, f, out.Commands(), 1);
            CHECK_MSG(std::fabs(out.position[0] - previous) <= 0.6 * 0.001,
                      "step %d moved %.17g", k, out.position[0] - previous);
            previous = out.position[0];
        }
    }
}

/// Fixed-seed adversarial fuzz: dt NaN, infinite, negative, denormal or
/// huge; targets up to the double range; non-finite and missing
/// measurements; unlimited, equal and wide limits; a robot switched on
/// outside its limits; extreme caps and tick rates. On every step a
/// running command is finite, inside its limits (or, from outside,
/// never further out), within maxVelocity * dt of the one before, and a
/// tripped one is what onTrip says.
void
TestAdversarialFuzz()
{
    uint64_t s = 0x1234567ull;
    const auto next = [&s]() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    };
    const auto unit = [&]() { return double(next() % 2000001) / 1000000.0 - 1.0; };
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto wildDt = [&]() {
        switch (next() % 12) {
        case 0: return nan;
        case 1: return inf;
        case 2: return -inf;
        case 3: return 1e308 * unit();
        case 4: return 1e-320;
        case 5: return -1.0;
        case 6: return 0.0;
        case 7: return 1e300;
        default: return 0.0001 + double(next() % 1000) / 100000;
        }
    };
    const auto wildTarget = [&]() {
        switch (next() % 6) {
        case 0: return next() & 1 ? 1.7e308 : -1.7e308;
        case 1: return 1e6 * unit();
        default: return 3 * unit();
        }
    };
    size_t running = 0, resets = 0;
    for (int round = 0; round < 400; ++round) {
        const size_t n = 1 + next() % 4;
        Program p = RobotProgram(n, next() % 5 == 0 ? 1e-300 : 1 + double(next() % 999),
                                 next() % 3 != 0);
        SafetyDef &sd = p.safeties[0];
        const int vm = int(next() % 4);
        sd.maxVelocity = vm == 0 ? 1e-300 : vm == 1 ? 1e300 : 0.1 + double(next() % 100) / 10;
        sd.maxTorque = next() % 3 == 0 ? 5 : 0;
        sd.watchdog = next() % 4 == 0 ? 1e300 : 0.01 + double(next() % 100) / 1000;
        sd.onTrip = OnTrip(next() % 3);
        for (size_t j = 0; j < sd.lowerLimits.size(); ++j) {
            sd.lowerLimits[j] = -3 * double(next() % 100) / 100;
            sd.upperLimits[j] = next() % 5 == 0 ? sd.lowerLimits[j]
                                                : 3 * double(next() % 100) / 100;
        }
        auto loop = MakeLoop(p);
        CHECK(loop);
        if (!loop)
            return;
        std::vector<double> lo(n), hi(n);
        for (size_t j = 0; j < n; ++j) {
            lo[j] = loop->GetLowerLimit(j);
            hi[j] = loop->GetUpperLimit(j);
        }
        Out out(n);
        const JointCommands c = out.Commands();
        std::vector<double> meas(n), sent(n), vel(n), eff(n), tgt(n), prev(n), held(n, nan);
        for (size_t j = 0; j < n; ++j)
            meas[j] = next() % 4 == 0 ? 10 * unit() : unit();
        bool havePrev = false;
        const JointMode tripMode = sd.onTrip == OnTrip::HoldPose ? JointMode::Hold
                                   : sd.onTrip == OnTrip::Damp   ? JointMode::Damp
                                                                 : JointMode::ZeroTorque;
        TripReason before = TripReason::None;
        for (int k = 0; k < 3000; ++k) {
            const uint64_t r = next();
            if (r % 7 == 0) {
                for (size_t j = 0; j < n; ++j)
                    tgt[j] = wildTarget();
                loop->PublishTargets(uint64_t(k), tgt.data(), n);
            }
            if (r % 1301 == 0)
                loop->SetEStop(true);
            if (r % 1303 == 0)
                loop->SetEStop(false);
            const double dt = (r >> 8) % 9 == 0 ? wildDt() : 0.001;
            sent = meas;
            if ((r >> 16) % 97 == 0)
                sent[next() % n] = next() & 1 ? nan : inf;
            for (size_t j = 0; j < n; ++j) {
                eff[j] = 4 * unit();
                vel[j] = unit();
            }
            if ((r >> 30) % 89 == 0)
                vel[0] = nan;
            JointFeedback f;
            f.position = (r >> 24) % 211 == 0 ? nullptr : sent.data();
            f.velocity = vel.data();
            f.effort = eff.data();
            TripReason t = loop->Step(dt, f, c, n);
            if (before != TripReason::None)
                CHECK(t == before);
            // The first Step that knew every position starts from them.
            if (std::isnan(held[0]) && f.position) {
                bool all = true;
                for (size_t j = 0; j < n; ++j)
                    all = all && std::isfinite(f.position[j]);
                if (all)
                    held = sent;
            }
            if (t == TripReason::None) {
                ++running;
                for (size_t j = 0; j < n; ++j) {
                    const double x = out.position[j];
                    CHECK_MSG(std::isfinite(x) && std::isfinite(out.velocity[j]),
                              "round %d step %d: %g %g", round, k, x, out.velocity[j]);
                    CHECK(std::fabs(out.velocity[j]) <= sd.maxVelocity);
                    if (havePrev) {
                        const double p0 = prev[j];
                        if (p0 >= lo[j] && p0 <= hi[j])
                            CHECK_MSG(x >= lo[j] && x <= hi[j], "round %d step %d: %.17g",
                                      round, k, x);
                        else
                            CHECK(std::max(lo[j] - x, x - hi[j]) <=
                                  std::max(lo[j] - p0, p0 - hi[j]));
                        CHECK_MSG(std::fabs(x - p0) <= sd.maxVelocity * dt,
                                  "round %d step %d moved %.17g, cap %.17g", round, k,
                                  x - p0, sd.maxVelocity * dt);
                    }
                    prev[j] = held[j] = x;
                    meas[j] = x + 0.001 * unit();
                }
                havePrev = true;
            } else {
                for (size_t j = 0; j < n; ++j) {
                    CHECK(out.mode[j] == tripMode);
                    CHECK(out.velocity[j] == 0 && out.effort[j] == 0);
                    const bool measuredKnown =
                        f.position && sd.onTrip != OnTrip::HoldPose && [&]() {
                            for (size_t i = 0; i < n; ++i)
                                if (!std::isfinite(f.position[i]))
                                    return false;
                            return true;
                        }();
                    const double expect = measuredKnown ? f.position[j] : held[j];
                    CHECK_MSG(out.position[j] == expect ||
                                  (std::isnan(expect) && std::isnan(out.position[j])),
                              "round %d step %d: tripped command %g, expected %g", round,
                              k, out.position[j], expect);
                }
                if (next() % 40 == 0) {
                    for (size_t j = 0; j < n; ++j)
                        tgt[j] = unit();
                    loop->PublishTargets(uint64_t(k), tgt.data(), n);
                    JointFeedback rf;
                    rf.position = meas.data();
                    rf.effort = eff.data();
                    if (loop->Reset(rf, n)) {
                        ++resets;
                        prev = meas;
                        held = meas;
                        havePrev = true;
                        t = TripReason::None;
                    }
                }
            }
            before = t;
        }
    }
    CHECK(running > 100000 && resets > 1000);
}

void
TestNoAllocation()
{
#ifndef ROBOT_TEST_NO_COUNTING
    auto loop = MakeLoop(RobotProgram(8));
    Out out(8);
    const std::vector<double> start(8, 0.0);
    std::vector<double> target(8, 0.3);
    double scale = 1;
    loop->SetDynamics(Gravity, &scale);
    const JointFeedback f = At(start);
    const JointCommands commands = out.Commands();
    counting = true;
    for (int k = 0; k < 5000; ++k) {
        if (k % 20 == 0)
            loop->PublishTargets(uint64_t(k), target.data(), 8);
        if (k == 3000)
            loop->SetEStop(true);
        if (k == 3500) {
            loop->SetEStop(false);
            loop->PublishTargets(uint64_t(k), target.data(), 8);
            loop->Reset(f, 8);
        }
        loop->Step(0.001, f, commands, 8);
        (void)loop->GetTrip();
    }
    counting = false;
    CHECK_MSG(allocations == 0, "%zu allocation(s) in PublishTargets, Step and Reset",
              size_t(allocations));
#endif
}

} // namespace

int
main()
{
    TestCreate();
    TestInterpolation();
    TestLimitsAndVelocity();
    TestPublishRefusals();
    TestWatchdog();
    TestEStop();
    TestTorqueAndDynamics();
    TestBadInput();
    TestDeterminism();
    TestFuzz();
    TestEStopPulse();
    TestTripBeforeKnownPose();
    TestExtremeValues();
    TestAdversarialFuzz();
    TestNoAllocation();
    return robotTest::Finish("brainRobotJointLoop");
}
