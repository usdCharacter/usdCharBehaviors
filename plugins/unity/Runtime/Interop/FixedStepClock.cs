#nullable enable
using System;

namespace UsdBrain
{
    /// <summary>
    /// A fixed-step accumulator keyed to a brain's tick period. The engine feeds it the
    /// time that passed (in Unity, Time.fixedDeltaTime from FixedUpdate); it answers how
    /// many whole brain ticks to run. The period is the program's, not the engine's fixed
    /// step: with a 60 Hz brain and a 50 Hz physics step, some physics steps run one tick and
    /// some two, and the remainder carries over. The step is never scaled. At most
    /// <see cref="MaxStepsPerAdvance"/> ticks run per call; the time past that is dropped and
    /// counted in <see cref="DroppedSteps"/>, so a long hitch slows the brain down instead
    /// of stalling the frame.
    /// </summary>
    public sealed class FixedStepClock
    {
        // A tick is due when the accumulator is within this fraction of a period of it, so
        // a fixed step equal to the period in float precision still runs one tick per step.
        const double Tolerance = 1e-6;

        public FixedStepClock(double period, int maxStepsPerAdvance = 4)
        {
            if (!(period > 0) || double.IsInfinity(period))
                throw new ArgumentOutOfRangeException(nameof(period), "the period must be positive and finite");
            if (maxStepsPerAdvance < 1)
                throw new ArgumentOutOfRangeException(nameof(maxStepsPerAdvance), "at least one step per advance");
            Period = period;
            MaxStepsPerAdvance = maxStepsPerAdvance;
        }

        /// <summary>Seconds per tick.</summary>
        public double Period { get; }
        public int MaxStepsPerAdvance { get; set; }
        /// <summary>Seconds accumulated and not yet run, in [0, Period).</summary>
        public double Accumulator { get; private set; }
        /// <summary>Ticks dropped by the per-advance limit since construction or <see cref="Reset"/>.</summary>
        public long DroppedSteps { get; private set; }

        /// <summary>Adds <paramref name="deltaSeconds"/> (negative and non-finite values count as 0) and returns how many ticks to run now.</summary>
        public int Advance(double deltaSeconds)
        {
            if (deltaSeconds > 0 && !double.IsInfinity(deltaSeconds))
                Accumulator += deltaSeconds;
            double due = Math.Floor(Accumulator / Period + Tolerance);
            if (due <= 0)
                return 0;
            int steps;
            if (due > MaxStepsPerAdvance)
            {
                DroppedSteps += (long)due - MaxStepsPerAdvance;
                steps = MaxStepsPerAdvance;
            }
            else
            {
                steps = (int)due;
            }
            Accumulator -= due * Period;
            if (Accumulator < 0)
                Accumulator = 0;
            return steps;
        }

        /// <summary>
        /// How far render time is between the last tick and the next, in [0, 1]:
        /// (Accumulator + <paramref name="sinceAdvance"/>) / Period, where sinceAdvance is the
        /// time since the last <see cref="Advance"/> (in Unity, Time.time - Time.fixedTime).
        /// </summary>
        public float Alpha(double sinceAdvance = 0)
        {
            double a = (Accumulator + Math.Max(0, sinceAdvance)) / Period;
            return a <= 0 ? 0f : a >= 1 ? 1f : (float)a;
        }

        public void Reset()
        {
            Accumulator = 0;
            DroppedSteps = 0;
        }
    }
}
