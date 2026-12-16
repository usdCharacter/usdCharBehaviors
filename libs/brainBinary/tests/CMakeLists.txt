# Plain executables: exit status 0 is a pass. No test framework.
# Arguments after the name are passed to the test.
function(brain_binary_test name)
    add_executable(${name} ${name}.cpp testProgram.h)
    target_link_libraries(${name} PRIVATE brainBinary)
    brain_apply_flags(${name})
    add_test(NAME ${name} COMMAND ${name} ${ARGN})
endfunction()

brain_binary_test(brainBinaryRoundTripTest)
brain_binary_test(brainBinaryRefusalTest)
brain_binary_test(brainBinaryFuzzTest)
# The worked example as the format 1 writer wrote it, for the 1 to 2 step.
brain_binary_test(brainBinaryUpgradeTest
    "${PROJECT_SOURCE_DIR}/tests/fixtures/example_v1.brainexec")
brain_binary_test(brainBinaryRigPinTest)
brain_binary_test(brainBinaryLimitsTest)
