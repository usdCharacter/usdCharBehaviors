#ifndef USDBRAIN_HARDWARE_ROS2_CONTROL_INCLUDE_BRAIN_ROS2_CONTROL_BRAIN_JOINT_LOOP_CONTROLLER_H
#define USDBRAIN_HARDWARE_ROS2_CONTROL_INCLUDE_BRAIN_ROS2_CONTROL_BRAIN_JOINT_LOOP_CONTROLLER_H

/// UNBUILT AND UNTESTED: written against the ros2_control API of ROS 2
/// Jazzy without a ROS 2 installation to compile it with. See README.md.
///
/// A ros2_control controller over brain::JointLoop. All of the logic is
/// JointLoop's; this class reads state interfaces, calls Step, and writes
/// command interfaces.

#include "brainRobot/jointLoop.h"

#include "controller_interface/controller_interface.hpp"
#include "rclcpp/rclcpp.hpp"
#include "rclcpp_lifecycle/state.hpp"
#include "std_msgs/msg/bool.hpp"
#include "std_msgs/msg/float64_multi_array.hpp"
#include "std_msgs/msg/u_int8.hpp"
#include "std_srvs/srv/trigger.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace brain_ros2_control {

class BrainJointLoopController : public controller_interface::ControllerInterface {
public:
    controller_interface::CallbackReturn on_init() override;
    controller_interface::InterfaceConfiguration
    command_interface_configuration() const override;
    controller_interface::InterfaceConfiguration
    state_interface_configuration() const override;
    controller_interface::CallbackReturn
    on_configure(const rclcpp_lifecycle::State &previous_state) override;
    controller_interface::CallbackReturn
    on_activate(const rclcpp_lifecycle::State &previous_state) override;
    controller_interface::CallbackReturn
    on_deactivate(const rclcpp_lifecycle::State &previous_state) override;
    /// The inner step, on the controller manager's real-time thread.
    controller_interface::return_type
    update(const rclcpp::Time &time, const rclcpp::Duration &period) override;

private:
    std::unique_ptr<brain::JointLoop> loop_;
    std::vector<std::string> joints_; // hardware joint names, bridge order
    bool command_velocity_ = false, command_effort_ = false;
    bool state_velocity_ = false, state_effort_ = false;

    // Sized in on_configure; update allocates nothing.
    std::vector<double> position_, velocity_, effort_;
    std::vector<double> command_position_, command_velocity_values_,
        command_effort_values_;
    std::vector<brain::JointMode> command_mode_;

    std::atomic<bool> reset_requested_{false};
    uint8_t published_trip_ = 0xff;

    rclcpp::Subscription<std_msgs::msg::Float64MultiArray>::SharedPtr targets_;
    rclcpp::Subscription<std_msgs::msg::Bool>::SharedPtr estop_;
    rclcpp::Service<std_srvs::srv::Trigger>::SharedPtr reset_;
    rclcpp::Publisher<std_msgs::msg::UInt8>::SharedPtr trip_;
};

} // namespace brain_ros2_control

#endif
