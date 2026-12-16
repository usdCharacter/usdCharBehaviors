# brainRobot: the robot path. JointLoop is one HardwareBridge with its
# Safety: brain targets in, joint commands out, at the inner rate.
# USD-free; uses brainBinary for the Program and nothing else.
add_library(brainRobot STATIC jointLoop.cpp)
brain_apply_flags(brainRobot)
target_link_libraries(brainRobot PUBLIC brainBinary Threads::Threads)

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
