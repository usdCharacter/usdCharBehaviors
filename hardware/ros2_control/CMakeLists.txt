# brain_ros2_control: a ros2_control controller over brain::JointLoop.
# NOT part of usdBrain's build: nothing adds this directory, and it has
# never been configured or compiled (no ROS 2 where it was written). See
# README.md.
cmake_minimum_required(VERSION 3.16)
project(brain_ros2_control LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()

find_package(ament_cmake REQUIRED)
find_package(controller_interface REQUIRED)
find_package(hardware_interface REQUIRED)
find_package(pluginlib REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_lifecycle REQUIRED)
find_package(std_msgs REQUIRED)
find_package(std_srvs REQUIRED)
# usdBrain::brainRobot (JointLoop) and usdBrain::brainBinary (ReadProgram).
find_package(usdBrain CONFIG REQUIRED)

add_library(brain_ros2_control SHARED src/brain_joint_loop_controller.cpp)
target_include_directories(brain_ros2_control PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_link_libraries(brain_ros2_control PRIVATE
    usdBrain::brainRobot usdBrain::brainBinary)
ament_target_dependencies(brain_ros2_control PUBLIC
    controller_interface hardware_interface pluginlib rclcpp rclcpp_lifecycle
    std_msgs std_srvs)

pluginlib_export_plugin_description_file(
    controller_interface brain_ros2_control.xml)

install(TARGETS brain_ros2_control
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin)
install(DIRECTORY include/ DESTINATION include)

ament_export_include_directories(include)
ament_export_libraries(brain_ros2_control)
ament_export_dependencies(
    controller_interface hardware_interface pluginlib rclcpp rclcpp_lifecycle
    std_msgs std_srvs)
ament_package()
