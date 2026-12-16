# Plain executables: exit status 0 is a pass. No test framework.
function(brain_ops_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE brainOps)
    brain_apply_flags(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

brain_ops_test(brainOpsKernelsTest)
# Starts its threads before anything has touched the registry, so the
# built-in registration itself is raced. Run under ThreadSanitizer by the
# thread-sanitizer CI job.
brain_ops_test(brainOpsThreadsTest)
