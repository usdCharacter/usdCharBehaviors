#ifndef USDBRAIN_GODOT_CORE_FIXED_STEP_H
#define USDBRAIN_GODOT_CORE_FIXED_STEP_H

/// The tick driver's clock: turns variable frame time into whole fixed
/// steps of 1 / rate seconds. No Godot header.

#include <cstdint>

namespace usdbrain {

/// A fixed-step accumulator in fixed point.
///
/// Time is accumulated as a whole number of units of 2^-32 of one step.
/// Each Advance converts delta * rate * 2^32 to units with round to
/// nearest and carries the rounding remainder into the next Advance, so
/// rounding never drifts: after any number of frames the units are within
/// one unit of the exact sum. A step is due once the units are within
/// kTolerance (2^-24 of a step) of its boundary, so 250 frames of 1/50 s
/// at 60 Hz are exactly 300 steps, and the same total time chopped into
/// different frames gives the same step count. The step count is a pure
/// function of the sequence of deltas handed in.
///
/// Spikes: at most GetMaxStepsPerFrame steps come out of one Advance.
/// The whole steps beyond that are dropped (counted by
/// GetDroppedSteps), and the fraction of a step that was pending is
/// kept, so the interpolation alpha stays continuous. 0 means no limit.
class FixedStepClock {
public:
    /// \p rate in Hz; a rate that is not finite or not above 0 is taken
    /// as 60.
    explicit FixedStepClock(double rate = 60.0, uint32_t maxStepsPerFrame = 8);

    void SetRate(double rate);
    double GetRate() const { return _rate; }
    /// One step in seconds.
    double GetStepSeconds() const { return 1.0 / _rate; }

    void SetMaxStepsPerFrame(uint32_t maxSteps) { _maxSteps = maxSteps; }
    uint32_t GetMaxStepsPerFrame() const { return _maxSteps; }

    /// Adds \p deltaSeconds and returns how many whole steps are due now
    /// (at most GetMaxStepsPerFrame). A negative or non-finite delta adds
    /// nothing.
    uint32_t Advance(double deltaSeconds);

    /// The fraction of a step accumulated past the last step, in [0, 1).
    double GetAlpha() const;
    /// The same fraction as seconds.
    double GetPendingSeconds() const { return GetAlpha() / _rate; }

    /// Steps Advance returned since construction or Reset.
    uint64_t GetStepCount() const { return _steps; }
    /// Whole steps the spike clamp dropped since construction or Reset.
    uint64_t GetDroppedSteps() const { return _dropped; }

    /// Forgets pending time and the counters.
    void Reset();

    static constexpr int64_t kUnitsPerStep = int64_t(1) << 32;
    static constexpr int64_t kTolerance = int64_t(1) << 8;

private:
    double _rate = 60.0;
    uint32_t _maxSteps = 8;
    // Units past the last step; within kTolerance below 0 after a step
    // taken early by the tolerance.
    int64_t _units = 0;
    // The rounding remainder of the last conversion, in units, |carry| <= 0.5.
    double _carry = 0.0;
    uint64_t _steps = 0;
    uint64_t _dropped = 0;
};

} // namespace usdbrain

#endif
