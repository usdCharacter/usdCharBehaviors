namespace UsdBrain.Tests
{
    public static class ClockTests
    {
        /// <summary>A 60 Hz brain under a 50 Hz physics step runs 60 ticks a second, some steps one tick and some two.</summary>
        [Test]
        public static void TickRateIndependentOfTheFixedStep()
        {
            var clock = new FixedStepClock(1.0 / 60.0);
            int total = 0, ones = 0, twos = 0;
            for (int i = 0; i < 500; ++i)
            {
                int n = clock.Advance(0.02);
                total += n;
                ones += n == 1 ? 1 : 0;
                twos += n == 2 ? 1 : 0;
            }
            Check.Equal(600, total, "ticks in 10 s");
            Check.True(ones > 0 && twos > 0, "one tick on most steps, two on some");
            Check.Equal(0L, clock.DroppedSteps, "nothing dropped");
        }

        /// <summary>A fixed step equal to the period in float precision runs exactly one tick per step.</summary>
        [Test]
        public static void EqualStepRunsOneTickEachTime()
        {
            var clock = new FixedStepClock(1.0 / 60.0);
            float fixedDelta = 1.0f / 60.0f;
            for (int i = 0; i < 100000; ++i)
                Check.Equal(1, clock.Advance(fixedDelta), $"step {i}");
        }

        /// <summary>A hitch runs at most the limit and drops the rest.</summary>
        [Test]
        public static void HitchesAreClamped()
        {
            var clock = new FixedStepClock(1.0 / 60.0, maxStepsPerAdvance: 4);
            Check.Equal(4, clock.Advance(1.0), "four steps");
            Check.Equal(56L, clock.DroppedSteps, "56 dropped");
            Check.True(clock.Accumulator >= 0 && clock.Accumulator < clock.Period, "the remainder is under a period");
            Check.Equal(0, clock.Advance(double.NaN), "NaN adds nothing");
            Check.Equal(0, clock.Advance(-1), "negative time adds nothing");
            Check.True(clock.Alpha() >= 0 && clock.Alpha(10) == 1, "alpha is clamped");
            clock.Reset();
            Check.True(clock.Accumulator == 0 && clock.DroppedSteps == 0, "reset");
        }
    }
}
