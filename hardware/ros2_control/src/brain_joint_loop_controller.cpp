// UNBUILT AND UNTESTED: written against the ros2_control API of ROS 2
// Jazzy without a ROS 2 installation to compile it with. See README.md.
#include "brain_ros2_control/brain_joint_loop_controller.hpp"

#include "brainBinary/binary.h"

#include "hardware_interface/types/hardware_interface_type_values.hpp"
#include "pluginlib/class_list_macros.hpp"

#include <fstream>
#include <iterator>

namespace brain_ros2_control {

using controller_interface::CallbackReturn;
using controller_interface::InterfaceConfiguration;
using controller_interface::interface_configuration_type;

CallbackReturn
BrainJointLoopController::on_init()
{
    try {
        auto_declare<std::string>("brainexec", "");
        auto_declare<int>("bridge", 0);
        auto_declare<bool>("command_velocity", false);
        auto_declare<bool>("command_effort", false);
        auto_declare<bool>("state_velocity", false);
        auto_declare<bool>("state_effort", false);
    } catch (const std::exception &e) {
        RCLCPP_ERROR(get_node()->get_logger(), "parameters: %s", e.what());
        return CallbackReturn::ERROR;
    }
    return CallbackReturn::SUCCESS;
}

CallbackReturn
BrainJointLoopController::on_configure(const rclcpp_lifecycle::State &)
{
    const auto node = get_node();
    const std::string path = node->get_parameter("brainexec").as_string();
    const int bridge = int(node->get_parameter("bridge").as_int());
    command_velocity_ = node->get_parameter("command_velocity").as_bool();
    command_effort_ = node->get_parameter("command_effort").as_bool();
    state_velocity_ = node->get_parameter("state_velocity").as_bool();
    state_effort_ = node->get_parameter("state_effort").as_bool();

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        RCLCPP_ERROR(node->get_logger(), "cannot open brainexec '%s'", path.c_str());
        return CallbackReturn::ERROR;
    }
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    brain::Program program;
    std::string error;
    if (!brain::ReadProgram(bytes.data(), bytes.size(), &program, &error)) {
        RCLCPP_ERROR(node->get_logger(), "%s: %s", path.c_str(), error.c_str());
        return CallbackReturn::ERROR;
    }
    if (bridge < 0) {
        RCLCPP_ERROR(node->get_logger(), "bridge must not be negative");
        return CallbackReturn::ERROR;
    }
    // A bridge without a Safety is not a valid program, so ReadProgram
    // has refused it already; Create checks the bridge index.
    loop_ = brain::JointLoop::Create(program, uint32_t(bridge), &error);
    if (!loop_) {
        RCLCPP_ERROR(node->get_logger(), "%s", error.c_str());
        return CallbackReturn::ERROR;
    }
    joints_.clear();
    for (const brain::BridgeJointDef &joint : program.bridges[size_t(bridge)].joints)
        joints_.push_back(joint.hardwareJoint);
    const size_t n = joints_.size();
    position_.assign(n, 0.0);
    velocity_.assign(n, 0.0);
    effort_.assign(n, 0.0);
    command_position_.assign(n, 0.0);
    command_velocity_values_.assign(n, 0.0);
    command_effort_values_.assign(n, 0.0);
    command_mode_.assign(n, brain::JointMode::Hold);

    // The brain's side. This callback's thread is the loop's one
    // publisher; data[0] is the brain tick, the rest the joint targets.
    targets_ = node->create_subscription<std_msgs::msg::Float64MultiArray>(
        "~/targets", rclcpp::SensorDataQoS(),
        [this](const std_msgs::msg::Float64MultiArray::SharedPtr message) {
            if (!loop_ || message->data.empty())
                return;
            const double tick = message->data[0];
            // A refused publication (wrong count, a value that is not
            // finite) publishes nothing: the watchdog sees no tick.
            loop_->PublishTargets(tick >= 0 ? uint64_t(tick) : 0,
                                  message->data.data() + 1,
                                  message->data.size() - 1);
        });
    estop_ = node->create_subscription<std_msgs::msg::Bool>(
        "~/estop", rclcpp::SystemDefaultsQoS(),
        [this](const std_msgs::msg::Bool::SharedPtr message) {
            if (loop_)
                loop_->SetEStop(message->data);
        });
    // Reset runs on the real-time thread, with the measured state: the
    // service only asks for it.
    reset_ = node->create_service<std_srvs::srv::Trigger>(
        "~/reset", [this](const std_srvs::srv::Trigger::Request::SharedPtr,
                          std_srvs::srv::Trigger::Response::SharedPtr response) {
            reset_requested_.store(true);
            response->success = true;
            response->message = "reset requested; ~/trip shows whether it passed";
        });
    trip_ = node->create_publisher<std_msgs::msg::UInt8>(
        "~/trip", rclcpp::QoS(1).transient_local());
    return CallbackReturn::SUCCESS;
}

InterfaceConfiguration
BrainJointLoopController::command_interface_configuration() const
{
    InterfaceConfiguration config;
    config.type = interface_configuration_type::INDIVIDUAL;
    for (const std::string &joint : joints_)
        config.names.push_back(joint + "/" + hardware_interface::HW_IF_POSITION);
    if (command_velocity_)
        for (const std::string &joint : joints_)
            config.names.push_back(joint + "/" + hardware_interface::HW_IF_VELOCITY);
    if (command_effort_)
        for (const std::string &joint : joints_)
            config.names.push_back(joint + "/" + hardware_interface::HW_IF_EFFORT);
    return config;
}

InterfaceConfiguration
BrainJointLoopController::state_interface_configuration() const
{
    InterfaceConfiguration config;
    config.type = interface_configuration_type::INDIVIDUAL;
    for (const std::string &joint : joints_)
        config.names.push_back(joint + "/" + hardware_interface::HW_IF_POSITION);
    if (state_velocity_)
        for (const std::string &joint : joints_)
            config.names.push_back(joint + "/" + hardware_interface::HW_IF_VELOCITY);
    if (state_effort_)
        for (const std::string &joint : joints_)
            config.names.push_back(joint + "/" + hardware_interface::HW_IF_EFFORT);
    return config;
}

CallbackReturn
BrainJointLoopController::on_activate(const rclcpp_lifecycle::State &)
{
    // The interfaces arrive in the order the configurations named them.
    const size_t n = joints_.size();
    const size_t commands = n * (1 + size_t(command_velocity_) + size_t(command_effort_));
    const size_t states = n * (1 + size_t(state_velocity_) + size_t(state_effort_));
    if (command_interfaces_.size() != commands || state_interfaces_.size() != states) {
        RCLCPP_ERROR(get_node()->get_logger(),
                     "expected %zu command and %zu state interfaces, got %zu and %zu",
                     commands, states, command_interfaces_.size(),
                     state_interfaces_.size());
        return CallbackReturn::ERROR;
    }
    return CallbackReturn::SUCCESS;
}

CallbackReturn
BrainJointLoopController::on_deactivate(const rclcpp_lifecycle::State &)
{
    // Deactivation is a stop: the loop is tripped and needs a reset
    // after the next activation.
    if (loop_)
        loop_->SetEStop(true);
    return CallbackReturn::SUCCESS;
}

controller_interface::return_type
BrainJointLoopController::update(const rclcpp::Time &, const rclcpp::Duration &period)
{
    const size_t n = joints_.size();
    size_t at = 0;
    for (size_t j = 0; j < n; ++j)
        position_[j] = state_interfaces_[at++].get_value();
    if (state_velocity_)
        for (size_t j = 0; j < n; ++j)
            velocity_[j] = state_interfaces_[at++].get_value();
    if (state_effort_)
        for (size_t j = 0; j < n; ++j)
            effort_[j] = state_interfaces_[at++].get_value();

    brain::JointFeedback measured;
    measured.position = position_.data();
    measured.velocity = state_velocity_ ? velocity_.data() : nullptr;
    measured.effort = state_effort_ ? effort_.data() : nullptr;

    if (reset_requested_.exchange(false))
        loop_->Reset(measured, n); // refused unless its preconditions hold

    brain::JointCommands commands;
    commands.position = command_position_.data();
    commands.velocity = command_velocity_values_.data();
    commands.effort = command_effort_values_.data();
    commands.mode = command_mode_.data();
    const brain::TripReason trip = loop_->Step(period.seconds(), measured, commands, n);

    // Position, velocity and effort interfaces cannot carry a mode: after
    // a trip the loop's command is a hold at its position with zero
    // velocity and effort, and that is what is written (README.md).
    at = 0;
    for (size_t j = 0; j < n; ++j)
        (void)command_interfaces_[at++].set_value(command_position_[j]);
    if (command_velocity_)
        for (size_t j = 0; j < n; ++j)
            (void)command_interfaces_[at++].set_value(command_velocity_values_[j]);
    if (command_effort_)
        for (size_t j = 0; j < n; ++j)
            (void)command_interfaces_[at++].set_value(command_effort_values_[j]);

    // Only on a change. A plain publish is not real-time safe; a build
    // for hardware should move this to a realtime_tools publisher.
    if (uint8_t(trip) != published_trip_) {
        published_trip_ = uint8_t(trip);
        std_msgs::msg::UInt8 message;
        message.data = published_trip_;
        trip_->publish(message);
    }
    return controller_interface::return_type::OK;
}

} // namespace brain_ros2_control

PLUGINLIB_EXPORT_CLASS(brain_ros2_control::BrainJointLoopController,
                       controller_interface::ControllerInterface)
