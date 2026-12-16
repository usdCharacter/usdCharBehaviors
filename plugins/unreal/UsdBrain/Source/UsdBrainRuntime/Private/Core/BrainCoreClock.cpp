#include "BrainCoreClock.h"

#include <cmath>

namespace UsdBrainCore
{

namespace
{
/// Frame times are sums of rounded doubles: a run of exact 1/60 s frames
/// can land a hair below a step. Anything within this fraction of a step
/// counts as a whole step, so a frame rate equal to the tick rate runs
/// exactly one step per frame.
constexpr double StepTolerance = 1e-7;
} // namespace

void FFixedStepClock::Configure(double InTickRate, uint32_t InMaxStepsPerFrame)
{
    TickRate = (InTickRate > 0.0 && std::isfinite(InTickRate)) ? InTickRate : 60.0;
    StepSeconds = 1.0 / TickRate;
    MaxStepsPerFrame = InMaxStepsPerFrame ? InMaxStepsPerFrame : 1;
    Reset();
}

void FFixedStepClock::Reset()
{
    Accumulator = 0.0;
    StepsRun = 0;
    StepsDropped = 0;
}

uint32_t FFixedStepClock::Advance(double DeltaSeconds)
{
    if (DeltaSeconds > 0.0 && std::isfinite(DeltaSeconds))
    {
        Accumulator += DeltaSeconds;
    }
    uint32_t Steps = 0;
    const double Threshold = StepSeconds * (1.0 - StepTolerance);
    while (Accumulator >= Threshold)
    {
        if (Steps == MaxStepsPerFrame)
        {
            // Drop the whole steps that did not fit; keep the fraction.
            const double Backlog = std::floor((Accumulator + StepSeconds * StepTolerance) / StepSeconds);
            StepsDropped += uint64_t(Backlog);
            Accumulator -= Backlog * StepSeconds;
            break;
        }
        Accumulator -= StepSeconds;
        ++Steps;
    }
    if (Accumulator < 0.0)
    {
        Accumulator = 0.0;
    }
    StepsRun += Steps;
    return Steps;
}

double FFixedStepClock::GetAlpha() const
{
    const double Alpha = Accumulator / StepSeconds;
    return Alpha < 0.0 ? 0.0 : (Alpha >= 1.0 ? 0.9999999 : Alpha);
}

} // namespace UsdBrainCore
