#ifndef BRAIN_ROBOT_JOINT_LOOP_H
#define BRAIN_ROBOT_JOINT_LOOP_H

/// brainRobot: the robot path between a brain and hardware. One JointLoop
/// is one HardwareBridge of a Program together with the Safety it names.
/// USD-free, and free of rigExec and of brainRuntime: it takes joint
/// targets as numbers and gives joint commands as numbers.
///
/// Two rates. The brain ticks at 30 to 60 Hz and, after each tick, hands
/// the loop one target angle per joint (PublishTargets). The inner loop
/// steps near 1 kHz (Step) on the hardware's real-time thread: it
/// interpolates from where its command stands to the newest target over
/// one brain tick, then puts that through Safety.
///
/// Safety runs on every Step and nothing reaches a command around it:
///  - joint limits: a position command stays inside [lower, upper];
///  - the velocity cap: a position command moves at most maxVelocity * dt
///    from the one before it, and the velocity command is at most
///    maxVelocity in size;
///  - the torque cap (maxTorque above 0): a measured effort above it
///    trips, and a feed-forward effort from the dynamics hook is clamped
///    to it;
///  - the watchdog: once a first target has arrived, more than `watchdog`
///    seconds of Steps without a new one trips;
///  - the e-stop: SetEStop(true) trips at the next Step.
/// A trip latches: every Step from then on commands what Safety's onTrip
/// says, until Reset succeeds.
///
/// Time is what the caller says it is: Step's dt. The loop reads no
/// clock, so the same sequence of calls gives the same commands, bit for
/// bit, and the watchdog counts the dt of the Steps made, not wall time:
/// an inner thread that stops calling Step is the hardware's own watchdog
/// to catch.
///
/// Dynamics are not here. The targets are kinematic, and a position
/// command says nothing about whether the robot can follow it; turning
/// targets into feasible joint commands is the integrator's, through a
/// whole-body controller downstream of the commands or through
/// SetDynamics, the one hook Step offers.
///
/// Threads. PublishTargets: one thread, the brain's. Step, Reset,
/// SetDynamics and the Get* of the loop's motion state: one thread, the
/// inner loop's. SetEStop, IsEStopRequested, GetTrip and IsTripped: any
/// thread. The hand-off between the two threads is wait-free on both
/// sides (three buffers and one atomic exchange), and nothing after
/// Create allocates, locks or blocks.

#include "brainBinary/program.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace brain {

/// What a command asks of a joint. Numbered as the C API's
/// brain_joint_mode.
enum class JointMode : uint8_t {
    /// Go to `position` at `velocity`, with `effort` as feed-forward.
    Position = 0,
    /// Stay at `position`: before the first target, and after a trip with
    /// OnTrip::HoldPose (the last command before the trip). A loop that
    /// tripped before any Step measured a finite position for every joint
    /// has no position to hold and writes NaN ("no position"): a drive
    /// must treat a NaN position as no command, the ros2_control
    /// convention, and never as a set point.
    Hold = 1,
    /// After a trip with OnTrip::Damp: zero velocity with the drive's
    /// damping; `position` is where the joint was last known to be.
    Damp = 2,
    /// After a trip with OnTrip::ZeroTorque: no effort at all.
    ZeroTorque = 3,
};

/// Why the loop tripped. Numbered as the C API's brain_trip_reason.
enum class TripReason : uint8_t {
    None = 0,
    EStop = 1,
    /// More than Safety's watchdog seconds of Steps without a new target.
    Watchdog = 2,
    /// A measured effort above maxTorque.
    Torque = 3,
    /// A Step the loop cannot act on: a dt that is not finite and above
    /// 0, a count other than the joint count, no command arrays, no
    /// measured positions on the first Step, or a measurement that is not
    /// finite.
    BadInput = 4,
    /// The dynamics hook refused the command.
    Dynamics = 5,
};

/// What the hardware reports, one value per joint in hardware order.
/// `position` is needed on the first Step and for Reset; any may be null
/// otherwise. A null `effort` leaves the torque cap unchecked.
struct JointFeedback {
    const double *position = nullptr; // rad
    const double *velocity = nullptr; // rad/s
    const double *effort = nullptr;   // N·m
};

/// Where Step writes, one value per joint in hardware order. All four
/// arrays are required.
struct JointCommands {
    double *position = nullptr;
    double *velocity = nullptr;
    double *effort = nullptr;
    JointMode *mode = nullptr;
};

/// The dynamics hook: called by Step, on the inner thread, for a command
/// in JointMode::Position, after limits and the velocity cap. It may
/// write a feed-forward effort per joint to \p effort (zero on entry),
/// which the loop then clamps to the torque cap; it may not change the
/// position or velocity. Returning false trips the loop
/// (TripReason::Dynamics). It must be real-time safe.
using JointDynamicsFn = bool (*)(void *ctx, size_t count,
                                 const double *position, const double *velocity,
                                 const JointFeedback &measured, double *effort);

class JointLoop {
public:
    ~JointLoop();
    JointLoop(const JointLoop &) = delete;
    JointLoop &operator=(const JointLoop &) = delete;

    /// A loop for bridge \p bridge of \p program, with the limits of the
    /// Safety that bridge names. Null with the reason for a program that
    /// fails ValidateProgram (a bridge without a Safety among them) or a
    /// bridge index out of range. The loop keeps nothing of \p program.
    /// It starts latched on TripReason::EStop when the Safety's estop is
    /// set, and otherwise waiting: until a first target arrives it holds
    /// the joints where the first Step measured them.
    static std::unique_ptr<JointLoop> Create(const Program &program,
                                             uint32_t bridge, std::string *error);

    size_t GetJointCount() const;
    /// The bridge's rate, Hz: the dt the integrator is expected to step
    /// at is 1 / GetRate(). Step takes any dt.
    double GetRate() const;
    /// Seconds one target is interpolated over: 1 / the program's tick
    /// rate.
    double GetTargetPeriod() const;
    double GetLowerLimit(size_t joint) const; // -infinity without limits
    double GetUpperLimit(size_t joint) const; // +infinity without limits
    double GetMaxVelocity() const;
    double GetMaxTorque() const; // 0: not checked
    double GetWatchdog() const;
    OnTrip GetOnTrip() const;

    /// Brain thread. The joint targets of brain tick \p tick, radians, in
    /// hardware order: the newest publication replaces any the inner loop
    /// has not taken yet. False, publishing nothing, for a count other
    /// than the joint count, a null array or a target that is not finite
    /// (the watchdog then sees no tick). \p tick is carried along for
    /// GetTargetTick and is not interpreted: a brain that was rolled back
    /// may publish a lower one.
    bool PublishTargets(uint64_t tick, const double *targets, size_t count);

    /// Inner thread. One step of \p dt seconds: takes the newest targets,
    /// runs Safety, and writes one command per joint. Returns the trip
    /// state after the step (TripReason::None while running). On
    /// TripReason::BadInput caused by missing command arrays or a wrong
    /// count nothing is written.
    TripReason Step(double dt, const JointFeedback &measured,
                    const JointCommands &commands, size_t count);

    /// Any thread. Requests (true) or withdraws (false) the e-stop. A
    /// request trips the loop at its next Step, even when it is withdrawn
    /// before that Step runs (a request is never lost to a withdrawal),
    /// and the trip stays latched after the request is withdrawn: only
    /// Reset ends it, and Reset refuses while a request is pending.
    void SetEStop(bool requested);
    bool IsEStopRequested() const;

    /// Inner thread. Ends a trip. It succeeds only when all of this
    /// holds, and otherwise changes nothing:
    ///  - the loop is tripped;
    ///  - no e-stop is requested;
    ///  - a target was published after the trip, so the brain is ticking
    ///    (for every reason, not only the watchdog);
    ///  - \p measured gives a finite position for every joint, and, when
    ///    the torque cap is checked and efforts are given, none above it.
    /// The loop then resumes from the measured positions: the command
    /// starts there and moves to the newest target under the velocity
    /// cap, so a robot that drifted while tripped is not snapped back.
    bool Reset(const JointFeedback &measured, size_t count);

    /// Any thread.
    TripReason GetTrip() const;
    bool IsTripped() const { return GetTrip() != TripReason::None; }

    /// Inner thread. The hook described at JointDynamicsFn; null removes
    /// it.
    void SetDynamics(JointDynamicsFn fn, void *ctx);

    /// Inner thread. Whether a first target has arrived, the target the
    /// loop is heading for, the brain tick it came with, and the last
    /// position commanded.
    bool HasTarget() const;
    double GetTarget(size_t joint) const;
    uint64_t GetTargetTick() const;
    double GetCommandedPosition(size_t joint) const;

private:
    /// Create's key to the constructor: nothing else can make one.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// For Create, which reaches it through std::make_unique.
    explicit JointLoop(_FactoryTag);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace brain

#endif
