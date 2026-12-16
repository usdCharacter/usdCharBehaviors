# brainTrace tests: plain executables over the brainRuntime test program
# (libs/brainRuntime/tests/testUtil.h) and the end-to-end example brains
# (tests/), both included read-only.
function(brain_trace_test name)
    add_executable(${name}Test ${ARGN})
    brain_apply_flags(${name}Test)
    target_include_directories(${name}Test PRIVATE
        "${PROJECT_SOURCE_DIR}/libs/brainRuntime/tests"
        "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(${name}Test PRIVATE brainTrace)
    add_test(NAME ${name} COMMAND ${name}Test)
    set_tests_properties(${name} PROPERTIES LABELS brainTrace)
endfunction()

brain_trace_test(brainTraceRoundTrip test_roundtrip.cpp)
brain_trace_test(brainTraceResume test_resume.cpp)
brain_trace_test(brainTraceVerify test_verify.cpp)
# The end-to-end example brains are compiled from their descriptions.
brain_trace_test(brainTraceGolden test_golden.cpp)
target_link_libraries(brainTraceGoldenTest PRIVATE brainCompile)
brain_trace_test(brainTraceFuzz test_fuzz.cpp)
brain_trace_test(brainTraceScript test_script.cpp)
# Replaces operator new, which the sanitizers do themselves.
if (NOT USDBRAIN_SANITIZE AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
    brain_trace_test(brainTraceNoAlloc test_noalloc.cpp)
endif()
brain_trace_test(brainTraceThreads test_threads.cpp)
target_link_libraries(brainTraceThreadsTest PRIVATE Threads::Threads)
