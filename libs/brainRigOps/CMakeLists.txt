# brainRigOps: the four blend ops usdBrain proposes for rigExec, as a
# rigExec op library. kernels.cpp is their math, free of rigExec; ops.cpp
# registers them. USD-free. Added by the root only after
# find_package(rigExec).
add_library(brainRigOps STATIC kernels.cpp ops.cpp)
brain_apply_flags(brainRigOps)
target_link_libraries(brainRigOps
    PUBLIC rigExec::rigExecOpCore
    PRIVATE rigExec::rigExecBuiltins)

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
