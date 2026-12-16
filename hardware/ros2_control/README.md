# brain_ros2_control

**Unbuilt and untested.** ROS 2 was not installed where this was written,
so this package has never been compiled, loaded by a controller manager or
run against hardware or a simulator. It is written against the documented
ros2_control API of ROS 2 Jazzy (`controller_interface::ControllerInterface`,
`pluginlib`, `rclcpp_lifecycle`) and is outside usdBrain's CMake build, its
tests, its lint and its CI. Treat it as a starting point to build, fix and
verify, not as a working controller.

It is deliberately thin. Everything that decides a command is in
`brain::JointLoop` (`libs/brainRobot`), which is built and tested in the
main tree: interpolation between brain targets, joint limits, the velocity
and torque caps, the watchdog, the latching e-stop, the trip behaviours and
the reset rules. See [docs/robot.md](../../docs/robot.md). This package only
moves numbers between ros2_control's interfaces and that class.

## What it is

`brain_ros2_control/BrainJointLoopController`, a ros2_control controller:

- `on_configure` loads a `.brainexec` (parameter `brainexec`), takes
  hardware bridge `bridge` (default 0) and builds a `JointLoop`. The
  joints are the bridge's hardware joints (`brain:hardwareJoints`), in its
  order. A program whose bridge names no Safety does not load.
- It claims `<joint>/position` command and state interfaces, and
  `<joint>/velocity` and `<joint>/effort` ones when the parameters
  `command_velocity`, `command_effort`, `state_velocity`, `state_effort`
  are true.
- `update` runs on the controller manager's real-time thread at its rate:
  it reads the state interfaces, calls `JointLoop::Step` with the period it
  is given, and writes the commands. It allocates nothing.
- Targets arrive on `~/targets` (`std_msgs/msg/Float64MultiArray`): the
  first element is the brain tick, the rest one angle per joint in
  radians. The process that ticks the brain publishes one after each
  tick. The subscription's thread is the loop's one publisher.
- `~/estop` (`std_msgs/msg/Bool`) requests or withdraws the e-stop.
  `~/reset` (`std_srvs/srv/Trigger`) asks for a reset, which the next
  `update` attempts with the measured state; the service answers whether a
  reset was requested, not whether it passed. `~/trip`
  (`std_msgs/msg/UInt8`, latched) carries the `brain::TripReason`.

## What it does not do

- **Modes.** `JointLoop` commands a mode per joint (`Position`, `Hold`,
  `Damp`, `ZeroTorque`). Through position, velocity and effort interfaces
  alone a controller cannot switch a drive into a damping or free mode, so
  after a trip this controller writes: the commanded position (the last
  safe one for `holdPose`, the measured one otherwise), velocity 0 and
  effort 0. A loop tripped before it ever measured a finite position
  (a hardware interface that reports NaN until it is up) writes NaN as
  the position, the ros2_control "no command" value. A robot that needs a real damped or torque-free stop needs a
  hardware interface with a mode switch, and this controller extended to
  drive it.
- **Dynamics.** Targets are kinematic. Nothing here checks that the robot
  can follow them; see "Dynamics before motors" in docs/robot.md.
- **The brain.** It does not tick a brain or evaluate a rig. Another
  process does and publishes targets.

## Building it (not done here)

In a ROS 2 Jazzy workspace with usdBrain installed
(`find_package(usdBrain)` must find `usdBrain::brainRobot`):

```sh
colcon build --packages-select brain_ros2_control \
    --cmake-args -DCMAKE_PREFIX_PATH=/path/to/usdBrain/install
```

Expect to fix things: API details differ between ROS 2 distributions
(for example whether `LoanedCommandInterface::set_value` returns a
value).
