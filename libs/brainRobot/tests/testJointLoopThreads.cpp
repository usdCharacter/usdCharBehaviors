// The hand-off between the brain thread and the inner thread, under load
// and under ThreadSanitizer: a producer publishes targets as fast as it
// can while a consumer steps and a third thread flips the e-stop. Every
// set of targets the inner loop takes is one the producer published,
// whole (all joints of one tick), and never an older one after a newer.
#include "robotTestSupport.h"

#include <atomic>
#include <cmath>
#include <thread>

using namespace brain;
using robotTest::MakeLoop;
using robotTest::Out;
using robotTest::RobotProgram;

namespace {

const size_t kJoints = 16;

/// Joint j's target at tick t: a value in [-0.9, 0.9] that names both.
double
TargetOf(uint64_t tick, size_t joint)
{
    return double((tick * 31 + joint * 7) % 1801) / 1000.0 - 0.9;
}

} // namespace

int
main()
{
    Program p = RobotProgram(kJoints);
    p.safeties[0].watchdog = 1000; // the scheduler is not under test
    auto loop = MakeLoop(p);
    CHECK(loop);
    if (!loop)
        return robotTest::Finish("brainRobotThreads");

    // The inner thread steps until it has taken this many publications
    // and come back from this many trips, or gives up at the step limit.
    const uint64_t kTaken = 20000, kResets = 20, kStepLimit = 50000000;
    std::atomic<bool> running{true};
    std::atomic<uint64_t> lastPublished{0};

    std::thread producer([&] {
        double targets[kJoints];
        uint64_t tick = 0;
        while (running.load(std::memory_order_acquire)) {
            ++tick;
            for (size_t j = 0; j < kJoints; ++j)
                targets[j] = TargetOf(tick, j);
            if (!loop->PublishTargets(tick, targets, kJoints))
                break;
            lastPublished.store(tick, std::memory_order_release);
            if (tick % 8 == 0)
                std::this_thread::yield();
        }
    });

    std::thread stopper([&] {
        // Requests the e-stop for a stretch, withdraws it for a longer
        // one, while the others run.
        uint64_t turn = 0;
        while (running.load(std::memory_order_acquire)) {
            loop->SetEStop(turn % 200 < 20);
            (void)loop->GetTrip();
            (void)loop->IsEStopRequested();
            ++turn;
            std::this_thread::yield();
        }
        loop->SetEStop(false);
    });

    // The inner thread is this one.
    Out out(kJoints);
    const std::vector<double> start(kJoints, 0.0);
    JointFeedback f;
    f.position = start.data();
    uint64_t lastTick = 0, taken = 0, torn = 0, backwards = 0, trips = 0, resets = 0;
    uint64_t steps = 0;
    for (; steps < kStepLimit && (taken < kTaken || resets < kResets); ++steps) {
        if (steps % 4 == 0)
            std::this_thread::yield();
        const TripReason trip = loop->Step(0.001, f, out.Commands(), kJoints);
        if (trip != TripReason::None) {
            ++trips;
            // Passes once the request is withdrawn and a target came.
            if (loop->Reset(f, kJoints))
                ++resets;
        }
        if (!loop->HasTarget())
            continue;
        const uint64_t tick = loop->GetTargetTick();
        if (tick != lastTick)
            ++taken;
        if (tick < lastTick)
            ++backwards;
        lastTick = tick;
        for (size_t j = 0; j < kJoints; ++j)
            if (loop->GetTarget(j) != TargetOf(tick, j))
                ++torn;
        for (size_t j = 0; j < kJoints; ++j)
            if (!(out.position[j] >= -1.0 && out.position[j] <= 1.0))
                ++torn;
    }
    running.store(false, std::memory_order_release);
    producer.join();
    stopper.join();

    // With everything quiet: the last tick published is the one the loop
    // ends on.
    loop->Step(0.001, f, out.Commands(), kJoints);
    if (loop->IsTripped())
        CHECK(loop->Reset(f, kJoints));
    loop->Step(0.001, f, out.Commands(), kJoints);
    CHECK(lastPublished > 0 && loop->GetTargetTick() == lastPublished);
    CHECK_MSG(torn == 0, "%llu torn frame(s)", static_cast<unsigned long long>(torn));
    CHECK(backwards == 0);
    CHECK(taken >= kTaken && resets >= kResets);
    std::printf("published %llu, taken %llu in %llu steps, %llu tripped steps, "
                "%llu resets\n",
                static_cast<unsigned long long>(lastPublished.load()),
                static_cast<unsigned long long>(taken),
                static_cast<unsigned long long>(steps),
                static_cast<unsigned long long>(trips),
                static_cast<unsigned long long>(resets));
    return robotTest::Finish("brainRobotThreads");
}
