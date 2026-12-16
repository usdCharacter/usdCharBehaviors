# Plain executables: exit status 0 is a pass.
function(brain_robot_test name source)
    add_executable(${name}Test ${source} robotTestSupport.h)
    brain_apply_flags(${name}Test)
    target_link_libraries(${name}Test PRIVATE brainRobot Threads::Threads)
    add_test(NAME ${name} COMMAND ${name}Test)
endfunction()

brain_robot_test(brainRobotJointLoop testJointLoop.cpp)
# The two-thread hand-off; the thread sanitizer job runs it.
brain_robot_test(brainRobotThreads testJointLoopThreads.cpp)
