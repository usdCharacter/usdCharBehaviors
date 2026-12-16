# The braintrace command line tests: braintraceTest.cmake holds the cases,
# golden/ the expected output. A fixture writes the example .brainexec
# files first (from tests/exampleBrain.h, included read-only).
add_executable(braintraceFixture fixture.cpp)
brain_apply_flags(braintraceFixture)
target_include_directories(braintraceFixture PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(braintraceFixture PRIVATE brainCompile brainBinary)

set(_braintrace_work "${CMAKE_CURRENT_BINARY_DIR}/work")
add_test(NAME braintraceFixture
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_braintrace_work}")
add_test(NAME braintraceFixtureWrite
    COMMAND braintraceFixture "${_braintrace_work}")
set_tests_properties(braintraceFixture PROPERTIES FIXTURES_SETUP braintraceDir)
set_tests_properties(braintraceFixtureWrite PROPERTIES
    FIXTURES_SETUP braintracePrograms FIXTURES_REQUIRED braintraceDir)

foreach (_case usage record dump export diff diverge errors embed)
    string(SUBSTRING "${_case}" 0 1 _first)
    string(SUBSTRING "${_case}" 1 -1 _rest)
    string(TOUPPER "${_first}" _first)
    add_test(NAME braintrace${_first}${_rest}
        COMMAND "${CMAKE_COMMAND}"
            "-DCASE=${_case}"
            "-DBRAINTRACE=$<TARGET_FILE:braintrace>"
            "-DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DWORK_DIR=${_braintrace_work}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/braintraceTest.cmake")
    set_tests_properties(braintrace${_first}${_rest} PROPERTIES
        LABELS braintrace FIXTURES_REQUIRED braintracePrograms)
endforeach()
