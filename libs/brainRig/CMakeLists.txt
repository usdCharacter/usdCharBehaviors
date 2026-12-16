# brainRig: brain::Host over rigExec::RigExecHostInputs, the rig table and
# pin of a .rigexec reader, and taps from its published op outputs.
# USD-free. Added by the root only after find_package(rigExec).
#
# rigExecRuntime carries the reader and the host input interface.
# rigExecBuiltins holds the handles of the standard and rig types
# (rigExecStd::DoubleType() and the rest), which TapReader matches an op
# output's type against.
add_library(brainRig STATIC rigBinding.cpp jointAngles.cpp)
brain_apply_flags(brainRig)
target_link_libraries(brainRig
    PUBLIC brainBinary rigExec::rigExecRuntime
    PRIVATE rigExec::rigExecBuiltins)

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
