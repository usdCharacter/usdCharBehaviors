# Plain executables: exit status 0 is a pass. The SDK's shared libraries
# are found through the build rpath.
function(brain_rig_ops_test name source)
    add_executable(${name}Test ${source} rigOpsTestSupport.h)
    brain_apply_flags(${name}Test)
    target_link_libraries(${name}Test PRIVATE ${ARGN})
    set_target_properties(${name}Test PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    add_test(NAME ${name} COMMAND ${name}Test ${BRAIN_RIG_OPS_TEST_ARGS})
    if (WIN32)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${rigExec_LIBRARY_DIR}")
    endif()
endfunction()

# The math alone.
brain_rig_ops_test(brainRigOpsKernels testKernels.cpp brainRigOps)

# The ops in the registry, in a compiled rigExec program, and driven by a
# brain.
brain_rig_ops_test(brainRigOpsOps testOps.cpp
    brainRigOps brainCompile brainRuntime brainBinary brainOps
    rigExec::rigExecOpCore rigExec::rigExecBuiltins)

# The ops inside a baked .rigexec, as far as the wire format carries them.
set(BRAIN_RIG_OPS_TEST_ARGS
    "${PROJECT_SOURCE_DIR}/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec")
brain_rig_ops_test(brainRigOpsRigexec testRigexec.cpp
    brainRigOps rigExec::rigExecRuntime rigExec::rigExecOpCore
    rigExec::rigExecBuiltins)
unset(BRAIN_RIG_OPS_TEST_ARGS)
