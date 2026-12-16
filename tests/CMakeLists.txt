# The end-to-end tests: the whole USD-free pipeline, the C API against
# the C++ runtime, golden determinism, cross-library checks, and (with
# rigExec) the full loop against a real .rigexec. Plain executables that
# return non-zero on failure.

function(brain_e2e_executable target)
    add_executable(${target} ${ARGN})
    brain_apply_flags(${target})
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

# brain_c is a shared library: on Windows its DLL is found through PATH.
function(brain_e2e_uses_brain_c)
    if (WIN32)
        set_tests_properties(${ARGN} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:brain_c>")
    endif()
endfunction()

if (MSVC)
    set(_brain_e2e_O0 /Od)
    set(_brain_e2e_O2 /O2)
else()
    set(_brain_e2e_O0 -O0)
    set(_brain_e2e_O2 -O2)
endif()

# a. The pipeline, and the C API against the C++ runtime.
brain_e2e_executable(brainE2EPipelineTest brainE2EPipeline.cpp)
target_link_libraries(brainE2EPipelineTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2EPipeline COMMAND brainE2EPipelineTest)
brain_e2e_uses_brain_c(brainE2EPipeline)

# b. Golden determinism: one source, one pair of pinned digests, built at
# two optimisation levels against the libraries as built...
foreach(_level O0 O2)
    brain_e2e_executable(brainE2EGolden${_level}Test brainE2EGolden.cpp)
    target_compile_options(brainE2EGolden${_level}Test PRIVATE
        ${_brain_e2e_${_level}})
    target_link_libraries(brainE2EGolden${_level}Test PRIVATE
        brainCompile brainRuntime brainBinary brainOps)
    add_test(NAME brainE2EGolden${_level} COMMAND brainE2EGolden${_level}Test)
endforeach()

# ...and with the runtime's and the op registry's own sources compiled
# into the test at -O0, so library code is compared at two levels too
# (the libraries themselves take the build type's flags).
set(_brain_e2e_library_sources)
foreach(_library brainRuntime brainOps)
    get_target_property(_sources ${_library} SOURCES)
    get_target_property(_source_dir ${_library} SOURCE_DIR)
    foreach(_source IN LISTS _sources)
        cmake_path(ABSOLUTE_PATH _source BASE_DIRECTORY "${_source_dir}"
            OUTPUT_VARIABLE _absolute)
        list(APPEND _brain_e2e_library_sources "${_absolute}")
    endforeach()
endforeach()
brain_e2e_executable(brainE2EGoldenSourcesO0Test
    brainE2EGolden.cpp ${_brain_e2e_library_sources})
target_compile_options(brainE2EGoldenSourcesO0Test PRIVATE ${_brain_e2e_O0})
# brainCompile brings libbrainOps along; the linker takes the op registry
# from this target's own objects, which come first.
target_link_libraries(brainE2EGoldenSourcesO0Test PRIVATE
    brainCompile brainBinary)
add_test(NAME brainE2EGoldenSourcesO0 COMMAND brainE2EGoldenSourcesO0Test)

# Cross-library checks: what the compiler emits against what the runtime
# and the C API do with it.
brain_e2e_executable(brainE2ECrossCheckTest brainE2ECrossCheck.cpp)
target_link_libraries(brainE2ECrossCheckTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2ECrossCheck COMMAND brainE2ECrossCheckTest)
brain_e2e_uses_brain_c(brainE2ECrossCheck)

# Random brains with fixed seeds: whatever the compiler accepts must
# load, run and roll back identically through the runtime and the C API.
brain_e2e_executable(brainE2ERandomTest brainE2ERandom.cpp)
target_link_libraries(brainE2ERandomTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2ERandom COMMAND brainE2ERandomTest)
brain_e2e_uses_brain_c(brainE2ERandom)

# d. The C API from C99. The driver loads the example's .brainexec, which
# a fixture test writes into the build tree first.
brain_e2e_executable(brainE2EWriteExample brainE2EWriteExample.cpp)
target_link_libraries(brainE2EWriteExample PRIVATE
    brainCompile brainBinary brainOps)
set(_brain_e2e_example "${CMAKE_CURRENT_BINARY_DIR}/example.brainexec")
add_test(NAME brainE2EWriteExample
    COMMAND brainE2EWriteExample "${_brain_e2e_example}")
set_tests_properties(brainE2EWriteExample PROPERTIES
    FIXTURES_SETUP brainE2EExample)

add_executable(brainE2ECApiC99Test brainE2ECApi.c)
brain_apply_flags(brainE2ECApiC99Test)
target_link_libraries(brainE2ECApiC99Test PRIVATE brain_c)
set_target_properties(brainE2ECApiC99Test PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    LINKER_LANGUAGE C)
if (NOT MSVC)
    target_compile_options(brainE2ECApiC99Test PRIVATE
        -Wpedantic -Wstrict-prototypes)
endif()
add_test(NAME brainE2ECApiC99
    COMMAND brainE2ECApiC99Test "${_brain_e2e_example}")
set_tests_properties(brainE2ECApiC99 PROPERTIES
    FIXTURES_REQUIRED brainE2EExample)
brain_e2e_uses_brain_c(brainE2ECApiC99)

# The same driver against the static library, linked as C++ so the
# standard library the archive needs comes along.
add_executable(brainE2ECApiStaticTest brainE2ECApi.c)
brain_apply_flags(brainE2ECApiStaticTest)
target_link_libraries(brainE2ECApiStaticTest PRIVATE brain_c_static)
set_target_properties(brainE2ECApiStaticTest PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    LINKER_LANGUAGE CXX)
add_test(NAME brainE2ECApiStatic
    COMMAND brainE2ECApiStaticTest "${_brain_e2e_example}")
set_tests_properties(brainE2ECApiStatic PROPERTIES
    FIXTURES_REQUIRED brainE2EExample)

# c. The full loop against a real rigExec program.
if (TARGET brainRig)
    set(USDBRAIN_E2E_RIGEXEC_FIXTURE
        "${PROJECT_SOURCE_DIR}/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec"
        CACHE FILEPATH "The .rigexec the brainE2ERig test drives")
    brain_e2e_executable(brainE2ERigTest brainE2ERig.cpp)
    target_link_libraries(brainE2ERigTest PRIVATE
        brainCompile brainRuntime brainBinary brainOps brainRig brain_c
        rigExec::rigExecRuntime rigExec::rigExecBuiltins)
    # The SDK's shared libraries are found through the build rpath.
    set_target_properties(brainE2ERigTest PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    if (USDBRAIN_E2E_RIGEXEC_FIXTURE)
        add_test(NAME brainE2ERig
            COMMAND brainE2ERigTest "${USDBRAIN_E2E_RIGEXEC_FIXTURE}")
        if (WIN32)
            # No rpath on Windows: the SDK's and brain_c's DLLs come from
            # PATH.
            set_tests_properties(brainE2ERig PROPERTIES
                ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${rigExec_LIBRARY_DIR};PATH=path_list_prepend:$<TARGET_FILE_DIR:brain_c>")
        endif()
    endif()
endif()
