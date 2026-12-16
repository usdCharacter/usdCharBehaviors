# Plain executables: exit status 0 is a pass. No test framework.
function(brain_binary_test name)
    add_executable(${name} ${name}.cpp testProgram.h)
    target_link_libraries(${name} PRIVATE brainBinary)
    brain_apply_flags(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

brain_binary_test(brainBinaryRoundTripTest)
brain_binary_test(brainBinaryRefusalTest)
brain_binary_test(brainBinaryFuzzTest)
brain_binary_test(brainBinaryUpgradeTest)
brain_binary_test(brainBinaryRigPinTest)
brain_binary_test(brainBinaryLimitsTest)
