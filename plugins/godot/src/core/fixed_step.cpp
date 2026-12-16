#include "core/fixed_step.h"

#include <cmath>

namespace usdbrain {

FixedStepClock::FixedStepClock(double rate, uint32_t maxStepsPerFrame)
    : _maxSteps(maxStepsPerFrame)
{
    SetRate(rate);
}

void
FixedStepClock::SetRate(double rate)
{
    _rate = (std::isfinite(rate) && rate > 0.0) ? rate : 60.0;
}

uint32_t
FixedStepClock::Advance(double deltaSeconds)
{
    if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0) {
        // A delta of more than 2^20 steps is clamped there before the
        // conversion so the unit count cannot overflow 64 bits.
        double steps = deltaSeconds * _rate;
        if (steps > 1048576.0)
            steps = 1048576.0;
        const double exact = steps * double(kUnitsPerStep) + _carry;
        const int64_t add = std::llround(exact);
        _carry = exact - double(add);
        _units += add;
    }
    const int64_t reach = _units + kTolerance;
    uint64_t due = reach > 0 ? uint64_t(reach / kUnitsPerStep) : 0;
    // Whole steps either run now or are dropped; only the fraction of a
    // step stays pending.
    _units -= int64_t(due) * kUnitsPerStep;
    if (_maxSteps != 0 && due > _maxSteps) {
        _dropped += due - _maxSteps;
        due = _maxSteps;
    }
    _steps += due;
    return uint32_t(due);
}

double
FixedStepClock::GetAlpha() const
{
    return _units > 0 ? double(_units) / double(kUnitsPerStep) : 0.0;
}

void
FixedStepClock::Reset()
{
    _units = 0;
    _carry = 0.0;
    _steps = 0;
    _dropped = 0;
}

} // namespace usdbrain
