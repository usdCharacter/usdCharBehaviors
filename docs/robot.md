# The robot path

A brain can drive hardware: a `HardwareBridge` lists joints, a `Safety`
sits between the brain and those joints, and `libs/brainRobot` is the code
that runs there. This page is the design, the exact Safety semantics, the
threading contract, and what is and is not verified.

```
brain tick (30-60 Hz)                     inner loop (~1 kHz, real-time thread)
---------------------                     -------------------------------------
Brain::Tick
rig evaluates
joint targets read  --PublishTargets-->   JointLoop::Step(dt, measured)
(JointAngleReader,                          take the newest targets
 or the brain's rig writes)                 interpolate towards them
                                            Safety: limits, velocity, torque,
                                                    watchdog, e-stop
                                            commands --> hardware
```

## Pieces

| Piece | Where | State |
|---|---|---|
| `SafetyDef`, `HardwareBridgeDef` in the program, the compiler's rules | `libs/brainBinary`, `libs/brainCompile` | built and tested |
| `JointLoop` | `libs/brainRobot` | built and tested, on a desk: no robot and no simulator has run it |
| Joint angles from an evaluated rig (`JointAngleReader`, `HingeAngle`) | `libs/brainRig` (needs rigExec) | built and tested against the rolling-ball fixture |
| C API (`brain_joint_loop_*`, `brain_program_bridge_*`, and `brain_rig_joint_angles_*` in the rig bridge) | `capi` | built and tested from C99 |
| ros2_control controller | `hardware/ros2_control` | **unbuilt and untested**: written without a ROS 2 installation |

## Nothing bypasses Safety

A `HardwareBridge` names its `Safety`. One that does not is refused
everywhere: the compiler reports `bridge-without-safety`,
`ValidateProgram` refuses the program, so `ReadProgram`, `WriteProgram`,
`Brain::Create` and `JointLoop::Create` do too. There is no way to make a
`JointLoop` without one, and a `JointLoop` is the only thing in this
repository that produces joint commands.

Drags reach hardware the same way. A held drag replaces the brain's write
to a rig input, the rig evaluates with it, and the joint targets read
afterwards go through the same `JointLoop`: drag-to-teleoperate is the
ordinary path, with the ordinary limits.

## Two rates

The brain ticks at `tickRate`. After each tick the host reads one target
angle per joint and calls `PublishTargets(tick, targets)`. The inner loop
calls `Step(dt, measured, commands)` at about the bridge's `rate`.

**Interpolation.** When `Step` finds a new publication it starts a
segment from *where its command stands* to the new target and runs it over
one brain tick (`1 / tickRate` seconds of `Step` time): the set point is
`from + (target − from) × elapsed / period`, and exactly the target once
`elapsed` reaches the period, where it stays until the next publication.
A target that arrives in the middle of a segment starts a new one from the
current command, so the set point is continuous. The rates need not
divide: `elapsed` is the sum of the `dt` passed in. The cost is one brain
tick of latency.

**Time is the caller's.** `JointLoop` reads no clock. Every duration in it
(the segment, the watchdog) is a sum of the `dt` of the `Step` calls made.
The same sequence of calls gives the same commands bit for bit. It also
means the watchdog measures *steps without a brain tick*, not wall time:
an inner thread that itself stops calling `Step` is for the hardware's own
watchdog to catch.

## What Safety does on every Step

In this order:

1. **Input check.** A `dt` that is not finite and above 0, a joint count
   that does not match, missing command arrays, a measurement that is not
   finite, or no measured positions on the very first step: trip
   `BadInput`.
2. **E-stop.** If a stop is requested, or was requested since the last
   step and withdrawn before it (a request is never lost to a quick
   withdrawal): trip `EStop`.
3. **Torque.** With `maxTorque` above 0 and measured efforts given: any
   `|effort| > maxTorque` trips `Torque`. `maxTorque` 0 means not checked.
4. **Watchdog.** Once a first target has been taken, each step without a
   new one adds its `dt`; more than `watchdog` seconds trips `Watchdog`.
   Before any target has ever arrived the loop is *waiting*, not tripped:
   it holds the joints where the first step measured them.
5. **Joint limits.** The set point is clamped to `[lower, upper]` (the
   Safety's limits, resolved at the scene walk; none means unlimited).
6. **Velocity cap.** The position command moves at most
   `maxVelocity × dt` from the previous one, and the velocity command,
   `(position − previous) / dt`, is clamped to `±maxVelocity`.
7. **Dynamics hook**, if one is set (below); its efforts are clamped to
   `±maxTorque` when the cap is on.

The invariants, which `brainRobotJointLoop` fuzzes with fixed seeds over
wild targets, uneven steps, spikes, stops and resets, and adversarially
over `dt` NaN, infinite, negative, denormal or huge, targets up to the
double range, non-finite and missing measurements, unlimited and
zero-width limits, and extreme caps and tick rates:

- a position and velocity command of a running loop is finite;
- a position command of a running loop is inside the joint's limits;
- two consecutive position commands differ by at most `maxVelocity × dt`;
- a velocity command is at most `maxVelocity` in size;
- a tripped loop commands what `onTrip` says and nothing else;
- a trip ends only by a `Reset` that returned true.

One case is deliberately outside the first: a robot **switched on outside
its limits**. The command starts where the joint is measured and comes
inside at the capped speed; it is never clamped into a jump, and it never
moves further out.

## Trips

A trip **latches**. The first reason is kept; later ones do not replace
it. While tripped, every step writes velocity 0, effort 0 and:

| `onTrip` | Mode | Position |
|---|---|---|
| `holdPose` | `Hold` | the last position commanded before the trip |
| `damp` | `Damp` | the measured position when given, else the last command |
| `zeroTorque` | `ZeroTorque` | the same |

A loop that trips **before it ever knew the pose** (its first steps
measured no finite position for every joint) has no last command and no
measurement: it writes position NaN, meaning *no position*, in whichever
mode. A drive must treat a NaN position as no command (the ros2_control
convention for command interfaces), never as a set point. It never
writes a made-up position such as 0, which a position-controlled drive
would jump to. A first step whose positions are finite starts from them
even when it trips on its velocities or efforts.

`Damp` and `ZeroTorque` are *modes*: what a drive does with them (apply
damping, cut current) is the hardware interface's. A hardware interface
with position commands only cannot express them.

**Reset.** `Reset(measured)` ends a trip only when all of this holds:

- the loop is tripped;
- no e-stop is requested (`SetEStop(false)` first: withdrawing the request
  does not by itself end the trip), and none was since the last step;
- a target was **published after the trip**, so the brain is ticking, for
  every trip reason and not only the watchdog;
- a finite measured position is given for every joint, and with the
  torque cap on and efforts given, none is over it.

It then resumes **from the measured positions**: the command starts there
and moves to the newest target under the velocity cap. A robot that
sagged or was pushed while tripped is not snapped back to where the
command was. `Safety.estop = true` starts the loop latched on `EStop`, to
be reset the same way.

## Threads

| Call | Thread |
|---|---|
| `PublishTargets` | one: the brain's |
| `Step`, `Reset`, `SetDynamics`, `HasTarget`, `GetTarget`, `GetTargetTick`, `GetCommandedPosition` | one: the inner loop's |
| `SetEStop`, `IsEStopRequested`, `GetTrip`, `IsTripped` | any |

The two sides meet in three buffers and one atomic exchange: the brain
writes its own buffer and swaps it in as the newest; the inner loop swaps
the newest out for its own. Neither side waits for the other, a
publication is always a whole set of targets from one tick, and the
newest replaces any the inner loop has not taken. After `Create`,
nothing allocates, locks or blocks: `brainRobotJointLoop` counts
allocations over `PublishTargets`, `Step` and `Reset`, and
`brainRobotThreads` runs a publisher, a stepper and an e-stop thread
against each other and checks every set of targets taken is one that was
published, whole and never older than the last (it is the test to run
under ThreadSanitizer).

## Authoring a bridge

The scene walk (`libs/brainLoader`, its [README](../libs/brainLoader/README.md))
compiles a `BrainHardwareBridge` and its `BrainSafety` from the stage:

- **`brain:joints`** lists the bridge's joints in hardware order. A target
  that is a joint prim of the rig (`RigExecJoint`) becomes a `PoseMatrix`
  joint: its index and parent come from the rig's joint table (the parent
  is its nearest ancestor joint), and its rig path is recorded for the
  bind-time check. A target that is a property is a scalar angle in
  radians: an `OpOutput` joint when the rig publishes it, else a
  `RigInput` joint (a double or float host input the brain writes).
- **`brain:hardwareJoints`** names each joint's hardware interface, one per
  entry of `brain:joints`.
- **`brain:hardwareAxes`** (uniform `float3[]`, one per joint) is each
  `PoseMatrix` joint's hinge axis in its rest frame; `RigExecJoint` has no
  axis attribute, so it is required for joint-prim targets.
- **Limits.** The Safety's `brain:limits` names a rig prim at or above the
  bridge's joints; each joint prim under it carries `physics:lowerLimit` and
  `physics:upperLimit` in degrees (the `UsdPhysicsRevoluteJoint` names and
  units), which the program holds in radians, in the joint order of the
  first bridge that names the Safety. A joint without both, or with them
  out of order, is the error `joint-limits`. One Safety holds one list, so
  two bridges naming one Safety with limits list the same joints.
- **Rates.** A joint loop steps at its bridge's `brain:rate`. The
  BrainRoot's `brain:innerRate` is informational: the program stores it,
  and a bridge rate that differs from a non-zero `innerRate` is the
  warning `inner-rate`.

## Where joint targets come from

A bridge joint (`BridgeJointDef`) names its source:

| Source | The target is | Read by |
|---|---|---|
| `PoseMatrix` | the hinge angle of rig joint `index` relative to joint `parent` and to their rest poses, about `axis` | `brain::JointAngleReader` over `RigExecRuntimeReader::GetJointPoseMatrices` and `GetJointRestMatrices` |
| `OpOutput` | published op output `index`, a `std:Double` or `std:Float` in radians | `JointAngleReader` |
| `RigInput` | the Float the brain last wrote to rig host input `index`, radians | the host, with `Brain::GetLastRigWrite` / `brain_get_last_rig_write` |

`RigInput` needs no rig at all: a brain whose bindings *are* joint
angles. `PoseMatrix` is for a rig whose joints are posed by IK and
constraints.

**Hinge angle, and what it assumes** (`HingeAngle` in
`libs/brainRig/jointAngles.h`). With row-vector matrices as the reader
gives them, `L = joint × parent⁻¹` and `R` the same of the rest matrices;
the joint's turn in its own rest frame is `Q = L × R⁻¹`, and the angle is
the twist of `Q` about the axis, in (−π, π]. Assumed:

- the matrices are rigid up to scale: their rows are orthonormalised
  first, which removes uniform scale and scale along a matrix's own axes;
  shear, and non-uniform scale on an ancestor, are not undone;
- the joint is a hinge: a rotation about any other axis is ignored, not
  reported;
- translation is not looked at, so a prismatic joint reads 0;
- a degenerate pose (a joint scaled to nothing, a non-finite matrix, a
  zero axis) has no angle: the read fails and nothing is published, so
  the loop's watchdog deals with it. It is never read as angle 0;
- the angle is within half a turn of rest. A joint that turns further
  wraps, which is wrong for a continuous joint: use an `OpOutput` or a
  `RigInput` for those. **This is a hazard, not only a wrong reading.**
  A joint whose rig pose oscillates across ±π gives targets that jump by
  nearly 2π between brain ticks, and `JointLoop` does exactly what it is
  told: it drives the joint the long way round, through its whole range
  (from one limit to the other when it has limits), at `maxVelocity`.
  Nothing in the loop detects the wrap. A `PoseMatrix` joint must have
  its rest pose chosen so that its whole range of motion stays well
  inside (−π, π] of it.

The program records each `PoseMatrix` joint's path as well as its index,
and `JointAngleReader::Create` refuses a rig whose joint at that index
has another path: the rig pin covers host inputs and op outputs, not the
joint list. The numeric tests build rotations by Rodrigues' formula, and
the reader test checks the rolling ball's `Roll` joint against the rig's
own roll output. The fixture has that one hinge; no humanoid rig has been
read.

`JointAngleReader::Read` allocates (the reader returns its matrices as
new vectors). It runs once per brain tick on the brain's thread, outside
`Brain::Tick` and outside `JointLoop::Step`. `ReadMatrices` takes matrices
the host already copied and allocates nothing; the C rig bridge
(`brain_rig_joint_angles_read`, `brain_rig_joint_angles_publish`) reads
through it from the matrices it keeps after each evaluation.

## Dynamics before motors

Rig targets are kinematic. A pose the rig reaches may ask for torques the
robot does not have, or put its centre of mass where it falls over.
`JointLoop` does **not** check that: limits and caps bound each joint
alone. Turning targets into physically feasible commands is the
integrator's responsibility, in one of two places:

- **downstream**: a whole-body controller, learned or model-based, takes
  the loop's position commands as references;
- **the hook**: `JointLoop::SetDynamics(fn, ctx)`. `Step` calls it for a
  running command, after limits and the velocity cap, with the commanded
  positions and velocities and the measurement. It may fill a
  feed-forward effort per joint (inverse dynamics, gravity compensation),
  which the loop clamps to the torque cap, and it may return false to
  trip the loop (`Dynamics`). It cannot change the position or velocity.
  It runs on the real-time thread and must be real-time safe. The hook is
  C++ only.

Nothing in this repository implements a dynamics model.

## What is not verified

- **Hardware and simulation.** Nothing here has commanded a motor or a
  simulated joint. The tests are unit tests on a desk.
- **ros2_control.** `hardware/ros2_control` has never been compiled.
- **Real-time behaviour.** "No allocation, no lock" is tested; latency,
  jitter and priority inversion on a real-time kernel are not.
- **Acceleration and jerk.** There is no acceleration cap. A velocity-
  capped command can still change velocity abruptly at a segment's start
  and end; a drive that needs smooth acceleration needs its own profile.
- **The whole loop with a real robot rig.** `PoseMatrix` extraction is
  tested on one hinge of one fixture.
- **`brain:innerRate`** is stored and reported; a `JointLoop` steps at
  whatever `dt` it is given, and the compiler only warns when a bridge's
  rate differs from it.
