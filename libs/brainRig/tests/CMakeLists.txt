# Where the real-reader tests find their .rigexec files. The default is the
# copies kept beside the tests: minimal.rigexec (usdRig tests/fixtures) and
# tutorial_rolling_ball.rigexec (usdRig docs/examples), both of the format
# version the rigExec SDK this builds against reads. Point it at another
# directory holding the two files to test against a newer bake, or set it
# empty to leave the real-reader tests out.
set(USDBRAIN_RIGEXEC_FIXTURE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    CACHE PATH "Directory of the .rigexec fixtures the brainRig tests open")

# The SDK's shared libraries (rigExecBuiltins, rigExecOpCore) are found
# through the build rpath, so ctest needs no LD_LIBRARY_PATH.
function(brain_rig_test target)
    add_executable(${target} ${ARGN})
    brain_apply_flags(${target})
    target_link_libraries(${target} PRIVATE
        brainRig rigExec::rigExecRuntime rigExec::rigExecBuiltins)
    set_target_properties(${target} PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
endfunction()

brain_rig_test(brainRigHostTest testRigHost.cpp)
add_test(NAME brainRigHost COMMAND brainRigHostTest)

brain_rig_test(brainRigMinimalTest testRigMinimal.cpp)
brain_rig_test(brainRigDriveTest testRigDrive.cpp)
brain_rig_test(brainRigJointAnglesTest testJointAngles.cpp)
# For tests/rigSupport.h, which publishes op outputs of a baked file.
target_include_directories(brainRigJointAnglesTest PRIVATE
    "${PROJECT_SOURCE_DIR}/tests")

if (USDBRAIN_RIGEXEC_FIXTURE_DIR)
    add_test(NAME brainRigMinimal COMMAND brainRigMinimalTest
        "${USDBRAIN_RIGEXEC_FIXTURE_DIR}/minimal.rigexec")
    add_test(NAME brainRigDrive COMMAND brainRigDriveTest
        "${USDBRAIN_RIGEXEC_FIXTURE_DIR}/tutorial_rolling_ball.rigexec")
    add_test(NAME brainRigJointAngles COMMAND brainRigJointAnglesTest
        "${USDBRAIN_RIGEXEC_FIXTURE_DIR}/tutorial_rolling_ball.rigexec")
    if (WIN32)
        # No rpath on Windows: the SDK's DLLs come from PATH.
        set_tests_properties(brainRigMinimal brainRigDrive brainRigJointAngles PROPERTIES
            ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${rigExec_LIBRARY_DIR}")
    endif()
endif()
if (WIN32)
    set_tests_properties(brainRigHost PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${rigExec_LIBRARY_DIR}")
endif()
