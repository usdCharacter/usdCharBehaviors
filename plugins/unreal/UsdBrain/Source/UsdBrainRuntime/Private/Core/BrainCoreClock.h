#pragma once

// The fixed-step accumulator of the tick driver. Engine-independent.
//
// Frame time accumulates; each whole step of 1 / tickRate seconds runs the
// brain once. The step is never scaled. A frame that would need more than
// MaxStepsPerFrame steps runs that many and drops the rest of the backlog
// (the simulation slows down instead of spiralling), keeping only the
// fraction of a step that was left over, so Alpha stays meaningful.

#include <cstdint>

namespace UsdBrainCore
{

class FFixedStepClock
{
public:
    /// TickRate in Hz (a rate of 0 or less, or not finite, gives 60).
    /// MaxStepsPerFrame of 0 means 1.
    void Configure(double TickRate, uint32_t MaxStepsPerFrame);
    /// Forgets the accumulated time and the counters.
    void Reset();

    /// Adds DeltaSeconds (negative and non-finite values count as 0) and
    /// returns how many steps to run now.
    uint32_t Advance(double DeltaSeconds);

    /// The fraction of a step accumulated past the last step, in [0, 1):
    /// the render interpolation weight between the last two steps.
    double GetAlpha() const;
    double GetStepSeconds() const { return StepSeconds; }
    double GetTickRate() const { return TickRate; }
    uint32_t GetMaxStepsPerFrame() const { return MaxStepsPerFrame; }
    /// Steps Advance returned since Reset.
    uint64_t GetStepsRun() const { return StepsRun; }
    /// Whole steps dropped by the clamp since Reset.
    uint64_t GetStepsDropped() const { return StepsDropped; }

private:
    double TickRate = 60.0;
    double StepSeconds = 1.0 / 60.0;
    double Accumulator = 0.0;
    uint32_t MaxStepsPerFrame = 4;
    uint64_t StepsRun = 0;
    uint64_t StepsDropped = 0;
};

} // namespace UsdBrainCore
