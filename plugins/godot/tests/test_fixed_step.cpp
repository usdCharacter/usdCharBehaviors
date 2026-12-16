// The tick driver's accumulator at several physics rates against several
// tick rates, with non-integer ratios, spikes and bad deltas.
#include "test_support.h"

#include "core/fixed_step.h"

#include <cmath>
#include <limits>
#include <vector>

using usdbrain::FixedStepClock;

namespace {

// Runs \p frames frames of 1/physicsHz at \p tickHz; returns the steps and
// fills the per-frame counts.
uint64_t
Run(double physicsHz, double tickHz, int frames, std::vector<uint32_t> *perFrame = nullptr)
{
    FixedStepClock clock(tickHz, 8);
    uint64_t total = 0;
    for (int f = 0; f < frames; ++f) {
        const uint32_t n = clock.Advance(1.0 / physicsHz);
        total += n;
        if (perFrame)
            perFrame->push_back(n);
    }
    CHECK(clock.GetStepCount() == total);
    CHECK(clock.GetDroppedSteps() == 0);
    return total;
}

} // namespace

TEST_SUITE(fixedStep)
{
    // Equal rates: one step per frame, every frame, for ten seconds.
    {
        std::vector<uint32_t> perFrame;
        CHECK(Run(60, 60, 600, &perFrame) == 600);
        bool allOne = true;
        for (uint32_t n : perFrame)
            allOne = allOne && n == 1;
        CHECK(allOne);
    }
    // Physics at twice the tick rate: 0, 1, 0, 1 ...
    {
        std::vector<uint32_t> perFrame;
        CHECK(Run(60, 30, 600, &perFrame) == 300);
        bool alternates = true;
        for (size_t i = 0; i < perFrame.size(); ++i)
            alternates = alternates && perFrame[i] == (i % 2 == 1 ? 1u : 0u);
        CHECK(alternates);
    }
    // Non-integer ratios: whole seconds give whole tick counts.
    CHECK(Run(144, 60, 144 * 5) == 300);
    CHECK(Run(50, 60, 50 * 5) == 300);
    CHECK(Run(60, 50, 60 * 5) == 250);
    CHECK(Run(120, 90, 120 * 4) == 360);
    CHECK(Run(240, 60, 240 * 3) == 180);
    {
        // Slower physics than ticks: 1 or 2 steps per frame, never more.
        std::vector<uint32_t> perFrame;
        CHECK(Run(50, 60, 50, &perFrame) == 60);
        uint32_t most = 0;
        for (uint32_t n : perFrame)
            most = n > most ? n : most;
        CHECK(most == 2);
    }
    // No drift over long runs: an hour of 144 Hz frames at 60 Hz, and
    // 100 000 frames of 1/50 s at 60 Hz, give exact step counts.
    CHECK(Run(144, 60, 144 * 3600) == 60 * 3600);
    CHECK(Run(50, 60, 100000) == 120000);
    CHECK(Run(60, 29.97, 60 * 100) == 2997);
    // A rate that is not an integer: 29.97 Hz over one second of 60 Hz
    // frames is 29 steps and 0.97 of the next.
    {
        FixedStepClock clock(29.97, 8);
        uint64_t total = 0;
        for (int f = 0; f < 60; ++f)
            total += clock.Advance(1.0 / 60.0);
        CHECK(total == 29);
        CHECK_MSG(test::Near(clock.GetAlpha(), 0.97, 1e-6), "alpha %f", clock.GetAlpha());
    }
    // Alpha after a fraction of a step.
    {
        FixedStepClock clock(60, 8);
        CHECK(clock.Advance(0.5 / 60.0) == 0);
        CHECK(test::Near(clock.GetAlpha(), 0.5, 1e-9));
        CHECK(test::Near(clock.GetPendingSeconds(), 0.5 / 60.0, 1e-12));
        CHECK(clock.Advance(0.75 / 60.0) == 1);
        CHECK(test::Near(clock.GetAlpha(), 0.25, 1e-9));
    }
    // Spike: a one-second hitch at 60 Hz runs the clamp's 8 steps and drops
    // the other 52 whole steps; the fraction of a step pending is kept.
    {
        FixedStepClock clock(60, 8);
        CHECK(clock.Advance(1.0) == 8);
        CHECK(clock.GetDroppedSteps() == 52);
        CHECK(test::Near(clock.GetAlpha(), 0.0, 1e-9));
        CHECK(clock.Advance(1.0 + 0.5 / 60.0) == 8);
        CHECK(clock.GetDroppedSteps() == 104);
        CHECK(test::Near(clock.GetAlpha(), 0.5, 1e-6));
        CHECK(clock.GetStepCount() == 16);
        // The next normal frame runs normally.
        CHECK(clock.Advance(0.5 / 60.0) == 1);
    }
    // No clamp: everything due runs.
    {
        FixedStepClock clock(60, 0);
        CHECK(clock.Advance(1.0) == 60);
        CHECK(clock.GetDroppedSteps() == 0);
    }
    // Deltas that add nothing.
    {
        FixedStepClock clock(60, 8);
        CHECK(clock.Advance(-1.0) == 0);
        CHECK(clock.Advance(std::numeric_limits<double>::quiet_NaN()) == 0);
        CHECK(clock.Advance(std::numeric_limits<double>::infinity()) == 0);
        CHECK(clock.Advance(0.0) == 0);
        CHECK(clock.GetAlpha() == 0.0);
        // A huge but finite delta is clamped before conversion.
        CHECK(clock.Advance(1e30) == 8);
    }
    // A bad rate falls back to 60 Hz.
    {
        FixedStepClock clock(0.0, 8);
        CHECK(clock.GetRate() == 60.0);
        clock.SetRate(-5);
        CHECK(clock.GetRate() == 60.0);
        clock.SetRate(std::numeric_limits<double>::quiet_NaN());
        CHECK(clock.GetRate() == 60.0);
    }
    // The same total time chopped into different frames gives the same
    // step count: power-of-two fractions of a step are exact in the
    // accumulator, and so are the common 1/60 and 1/120 frames at 60 Hz.
    {
        const double step = 1.0 / 60.0;
        FixedStepClock a(60, 0), b(60, 0), c(60, 0);
        uint64_t ta = 0, tb = 0, tc = 0;
        for (int i = 0; i < 1200; ++i)
            ta += a.Advance(step);
        for (int i = 0; i < 2400; ++i)
            tb += b.Advance(step / 2);
        const double pattern[] = {0.25, 0.5, 0.125, 0.125, 1.0, 2.0, 0.0625,
                                  0.9375}; // 5 steps per pattern
        for (int i = 0; i < 240; ++i)
            for (double p : pattern)
                tc += c.Advance(p * step);
        CHECK(ta == 1200);
        CHECK(tb == 1200);
        CHECK(tc == 1200);
        CHECK(c.GetAlpha() == 0.0);
    }
}
