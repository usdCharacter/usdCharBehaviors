#include "brainRobot/jointLoop.h"

#include "brainBinary/binary.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <new>
#include <vector>

namespace brain {

namespace {

constexpr uint32_t kIndexMask = 3;
constexpr uint32_t kFresh = 4;

bool
Finite(const double *values, size_t count)
{
    for (size_t k = 0; k < count; ++k)
        if (!std::isfinite(values[k]))
            return false;
    return true;
}

} // namespace

struct JointLoop::Impl {
    // From the program; fixed after Create.
    size_t count = 0;
    double rate = 0;
    double period = 0; // seconds a target is interpolated over
    double maxVelocity = 0;
    double maxTorque = 0;
    double watchdog = 0;
    OnTrip onTrip = OnTrip::HoldPose;
    std::vector<double> lower, upper;

    // The hand-off: three buffers of `count` targets and a tick each.
    // The brain thread owns buffer `back`, the inner thread buffer
    // `front`, and `middle` holds the index of the third with kFresh set
    // when it was published and not yet taken.
    std::vector<double> buffers; // 3 * count
    uint64_t ticks[3] = {0, 0, 0};
    uint32_t back = 0;  // brain thread only
    uint32_t front = 2; // inner thread only
    std::atomic<uint32_t> middle{1};

    std::atomic<bool> estop{false};
    // Set by every request and taken by the next Step: a request withdrawn
    // before the inner thread stepped still trips.
    std::atomic<bool> estopPulse{false};
    std::atomic<uint8_t> trip{uint8_t(TripReason::None)};

    // Inner thread only.
    bool started = false;   // the first Step set `last` from a measurement
    bool hasTarget = false; // a target was ever taken
    bool freshSinceTrip = false; // a target was published after the trip
    double elapsed = 0;     // seconds of Steps into the current target
    double sinceTarget = 0; // seconds of Steps since a target was taken
    uint64_t targetTick = 0;
    std::vector<double> from, target, last, scratch;
    JointDynamicsFn dynamics = nullptr;
    void *dynamicsCtx = nullptr;

    bool Take();
    void Trip(TripReason reason);
    void WriteTripped(const JointFeedback &measured, const JointCommands &out);
};

/// Takes the newest publication, if there is one, as the inner thread's
/// front buffer. True when it did.
bool
JointLoop::Impl::Take()
{
    if (!(middle.load(std::memory_order_acquire) & kFresh))
        return false;
    front = middle.exchange(front, std::memory_order_acq_rel) & kIndexMask;
    return true;
}

void
JointLoop::Impl::Trip(TripReason reason)
{
    if (trip.load(std::memory_order_relaxed) != uint8_t(TripReason::None))
        return; // the first reason stays
    trip.store(uint8_t(reason), std::memory_order_release);
    freshSinceTrip = false;
}

/// The command of a tripped loop. `last` is the last position commanded
/// before the trip and does not move while tripped. A loop that has never
/// known where its joints are (tripped before any Step measured a finite
/// position) has no position to hold: it commands NaN, "no position",
/// rather than a made-up one such as 0, which a drive would jump to.
void
JointLoop::Impl::WriteTripped(const JointFeedback &measured,
                              const JointCommands &out)
{
    const bool known = measured.position && Finite(measured.position, count);
    const double none = std::numeric_limits<double>::quiet_NaN();
    for (size_t j = 0; j < count; ++j) {
        out.velocity[j] = 0;
        out.effort[j] = 0;
        const double held = started ? last[j] : none;
        switch (onTrip) {
        case OnTrip::Damp:
            out.mode[j] = JointMode::Damp;
            out.position[j] = known ? measured.position[j] : held;
            break;
        case OnTrip::ZeroTorque:
            out.mode[j] = JointMode::ZeroTorque;
            out.position[j] = known ? measured.position[j] : held;
            break;
        default:
            out.mode[j] = JointMode::Hold;
            out.position[j] = held;
            break;
        }
    }
}

JointLoop::JointLoop(_FactoryTag) {}
JointLoop::~JointLoop() = default;

std::unique_ptr<JointLoop>
JointLoop::Create(const Program &program, uint32_t bridge, std::string *error)
{
    const auto fail = [error](const std::string &what) {
        if (error)
            *error = what;
        return nullptr;
    };
    std::string why;
    if (!ValidateProgram(program, &why))
        return fail("the program is not valid: " + why);
    if (bridge >= program.bridges.size())
        return fail("the program has " + std::to_string(program.bridges.size()) +
                    " hardware bridges; there is no bridge " +
                    std::to_string(bridge));
    const HardwareBridgeDef &b = program.bridges[bridge];
    // ValidateProgram holds that the bridge names a Safety.
    const SafetyDef &s = program.safeties[b.safety];
    try {
        std::unique_ptr<JointLoop> loop =
            std::make_unique<JointLoop>(_FactoryTag(0));
        loop->_impl = std::make_unique<Impl>();
        Impl &impl = *loop->_impl;
        impl.count = b.joints.size();
        impl.rate = b.rate;
        impl.period = 1.0 / program.tickRate;
        impl.maxVelocity = s.maxVelocity;
        impl.maxTorque = s.maxTorque;
        impl.watchdog = s.watchdog;
        impl.onTrip = s.onTrip;
        const double inf = std::numeric_limits<double>::infinity();
        impl.lower.assign(impl.count, -inf);
        impl.upper.assign(impl.count, inf);
        if (!s.lowerLimits.empty()) {
            impl.lower = s.lowerLimits;
            impl.upper = s.upperLimits;
        }
        impl.buffers.assign(3 * impl.count, 0.0);
        impl.from.assign(impl.count, 0.0);
        impl.target.assign(impl.count, 0.0);
        impl.last.assign(impl.count, 0.0);
        impl.scratch.assign(impl.count, 0.0);
        if (s.estop) {
            impl.estop.store(true);
            impl.trip.store(uint8_t(TripReason::EStop));
        }
        return loop;
    } catch (const std::bad_alloc &) {
        return fail("not enough memory for a joint loop of this bridge");
    }
}

size_t JointLoop::GetJointCount() const { return _impl->count; }
double JointLoop::GetRate() const { return _impl->rate; }
double JointLoop::GetTargetPeriod() const { return _impl->period; }
double JointLoop::GetMaxVelocity() const { return _impl->maxVelocity; }
double JointLoop::GetMaxTorque() const { return _impl->maxTorque; }
double JointLoop::GetWatchdog() const { return _impl->watchdog; }
OnTrip JointLoop::GetOnTrip() const { return _impl->onTrip; }

double
JointLoop::GetLowerLimit(size_t joint) const
{
    return joint < _impl->count ? _impl->lower[joint] : 0.0;
}

double
JointLoop::GetUpperLimit(size_t joint) const
{
    return joint < _impl->count ? _impl->upper[joint] : 0.0;
}

bool
JointLoop::PublishTargets(uint64_t tick, const double *targets, size_t count)
{
    Impl &impl = *_impl;
    if (!targets || count != impl.count || !Finite(targets, count))
        return false;
    double *buffer = impl.buffers.data() + size_t(impl.back) * impl.count;
    for (size_t j = 0; j < count; ++j)
        buffer[j] = targets[j];
    impl.ticks[impl.back] = tick;
    impl.back = impl.middle.exchange(impl.back | kFresh,
                                     std::memory_order_acq_rel) & kIndexMask;
    return true;
}

void
JointLoop::SetEStop(bool requested)
{
    if (requested)
        _impl->estopPulse.store(true, std::memory_order_release);
    _impl->estop.store(requested, std::memory_order_release);
}

bool
JointLoop::IsEStopRequested() const
{
    return _impl->estop.load(std::memory_order_acquire);
}

TripReason
JointLoop::GetTrip() const
{
    return TripReason(_impl->trip.load(std::memory_order_acquire));
}

void
JointLoop::SetDynamics(JointDynamicsFn fn, void *ctx)
{
    _impl->dynamics = fn;
    _impl->dynamicsCtx = ctx;
}

bool JointLoop::HasTarget() const { return _impl->hasTarget; }
uint64_t JointLoop::GetTargetTick() const { return _impl->targetTick; }

double
JointLoop::GetTarget(size_t joint) const
{
    return joint < _impl->count ? _impl->target[joint] : 0.0;
}

double
JointLoop::GetCommandedPosition(size_t joint) const
{
    return joint < _impl->count ? _impl->last[joint] : 0.0;
}

TripReason
JointLoop::Step(double dt, const JointFeedback &measured,
                const JointCommands &out, size_t count)
{
    Impl &impl = *_impl;
    const size_t n = impl.count;
    if (count != n || !out.position || !out.velocity || !out.effort || !out.mode) {
        impl.Trip(TripReason::BadInput);
        return GetTrip();
    }
    // A target published since the last Step is taken whatever else
    // happens, so the brain thread never runs out of buffers to write and
    // a Reset knows the brain is alive.
    const bool fresh = impl.Take();
    if (fresh && impl.trip.load(std::memory_order_relaxed) !=
                     uint8_t(TripReason::None))
        impl.freshSinceTrip = true;

    const bool dtOk = std::isfinite(dt) && dt > 0;
    const bool measuredOk =
        (!measured.position || Finite(measured.position, n)) &&
        (!measured.velocity || Finite(measured.velocity, n)) &&
        (!measured.effort || Finite(measured.effort, n));
    if (!impl.started) {
        // Where the joints are is where the command starts. A finite
        // position is enough to know that, even on a Step that trips on
        // its velocities or efforts: the trip then holds there.
        if (measured.position && Finite(measured.position, n)) {
            for (size_t j = 0; j < n; ++j)
                impl.last[j] = measured.position[j];
            impl.started = true;
        } else {
            impl.Trip(TripReason::BadInput);
        }
    }
    if (!dtOk || !measuredOk)
        impl.Trip(TripReason::BadInput);
    // Both are read, so a pulse is taken whatever the level says.
    const bool pulse = impl.estopPulse.exchange(false, std::memory_order_acq_rel);
    if (impl.estop.load(std::memory_order_acquire) || pulse)
        impl.Trip(TripReason::EStop);
    if (impl.maxTorque > 0 && measured.effort && measuredOk)
        for (size_t j = 0; j < n; ++j)
            if (std::fabs(measured.effort[j]) > impl.maxTorque)
                impl.Trip(TripReason::Torque);

    if (!IsTripped()) {
        if (fresh) {
            // Interpolation starts over from where the command stands.
            const double *buffer = impl.buffers.data() + size_t(impl.front) * n;
            for (size_t j = 0; j < n; ++j) {
                impl.from[j] = impl.last[j];
                impl.target[j] = buffer[j];
            }
            impl.targetTick = impl.ticks[impl.front];
            impl.hasTarget = true;
            impl.elapsed = 0;
            impl.sinceTarget = 0;
        } else if (impl.hasTarget) {
            impl.sinceTarget += dt;
            if (impl.sinceTarget > impl.watchdog)
                impl.Trip(TripReason::Watchdog);
        }
    }
    if (IsTripped()) {
        impl.WriteTripped(measured, out);
        return GetTrip();
    }
    if (!impl.hasTarget) {
        for (size_t j = 0; j < n; ++j) {
            out.position[j] = impl.last[j];
            out.velocity[j] = 0;
            out.effort[j] = 0;
            out.mode[j] = JointMode::Hold;
        }
        return TripReason::None;
    }

    impl.elapsed += dt;
    const double a = impl.elapsed >= impl.period ? 1.0 : impl.elapsed / impl.period;
    const double maxStep = impl.maxVelocity * dt;
    for (size_t j = 0; j < n; ++j) {
        // The interpolated set point, exactly the target once it is due.
        double want = a >= 1.0 ? impl.target[j]
                               : impl.from[j] + (impl.target[j] - impl.from[j]) * a;
        // A span beyond the double range overflows the form above (inf
        // times an `a` that underflowed to 0 is NaN); the convex form
        // cannot overflow there.
        if (!std::isfinite(want))
            want = impl.from[j] * (1.0 - a) + impl.target[j] * a;
        // Joint limits.
        if (want < impl.lower[j])
            want = impl.lower[j];
        if (want > impl.upper[j])
            want = impl.upper[j];
        // The velocity cap, as a cap on the step.
        double step = want - impl.last[j];
        if (step > maxStep)
            step = maxStep;
        if (step < -maxStep)
            step = -maxStep;
        if (!(step == step)) // NaN: a set point no form above could give
            step = 0;
        double position = impl.last[j] + step;
        if (!std::isfinite(position))
            position = impl.last[j];
        // Far from 0 the sum rounds, and may round to a step just over
        // the cap: walk it back to the last double within the cap.
        while (position - impl.last[j] > maxStep)
            position = std::nextafter(position, impl.last[j]);
        while (impl.last[j] - position > maxStep)
            position = std::nextafter(position, impl.last[j]);
        // The sum may round past a limit the set point was inside of. A
        // command that started outside its limits (a robot switched on
        // out of range) comes in at the capped speed and is not clamped
        // into a jump.
        if (impl.last[j] >= impl.lower[j] && position < impl.lower[j])
            position = impl.lower[j];
        if (impl.last[j] <= impl.upper[j] && position > impl.upper[j])
            position = impl.upper[j];
        double velocity = (position - impl.last[j]) / dt;
        if (velocity > impl.maxVelocity)
            velocity = impl.maxVelocity;
        if (velocity < -impl.maxVelocity)
            velocity = -impl.maxVelocity;
        out.position[j] = position;
        out.velocity[j] = velocity;
        out.effort[j] = 0;
        out.mode[j] = JointMode::Position;
    }
    if (impl.dynamics) {
        double *effort = impl.scratch.data();
        for (size_t j = 0; j < n; ++j)
            effort[j] = 0;
        if (!impl.dynamics(impl.dynamicsCtx, n, out.position, out.velocity,
                           measured, effort) ||
            !Finite(effort, n)) {
            impl.Trip(TripReason::Dynamics);
            impl.WriteTripped(measured, out);
            return GetTrip();
        }
        for (size_t j = 0; j < n; ++j) {
            double e = effort[j];
            if (impl.maxTorque > 0) {
                if (e > impl.maxTorque)
                    e = impl.maxTorque;
                if (e < -impl.maxTorque)
                    e = -impl.maxTorque;
            }
            out.effort[j] = e;
        }
    }
    for (size_t j = 0; j < n; ++j)
        impl.last[j] = out.position[j];
    return TripReason::None;
}

bool
JointLoop::Reset(const JointFeedback &measured, size_t count)
{
    Impl &impl = *_impl;
    const size_t n = impl.count;
    if (!IsTripped() || count != n)
        return false;
    // A request withdrawn since the last Step still counts: that Step
    // has not seen it yet.
    if (impl.estop.load(std::memory_order_acquire) ||
        impl.estopPulse.load(std::memory_order_acquire))
        return false;
    // A publication the inner thread has not stepped over yet counts too.
    if (impl.Take())
        impl.freshSinceTrip = true;
    if (!impl.freshSinceTrip)
        return false;
    if (!measured.position || !Finite(measured.position, n))
        return false;
    if (impl.maxTorque > 0 && measured.effort) {
        if (!Finite(measured.effort, n))
            return false;
        for (size_t j = 0; j < n; ++j)
            if (std::fabs(measured.effort[j]) > impl.maxTorque)
                return false;
    }
    const double *buffer = impl.buffers.data() + size_t(impl.front) * n;
    for (size_t j = 0; j < n; ++j) {
        impl.last[j] = measured.position[j];
        impl.from[j] = measured.position[j];
        impl.target[j] = buffer[j];
    }
    impl.targetTick = impl.ticks[impl.front];
    impl.started = true;
    impl.hasTarget = true;
    impl.elapsed = 0;
    impl.sinceTarget = 0;
    impl.freshSinceTrip = false;
    impl.trip.store(uint8_t(TripReason::None), std::memory_order_release);
    return true;
}

} // namespace brain
