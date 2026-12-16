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

# a. The pipeline, and the C API against the C++ runtime.
brain_e2e_executable(brainE2EPipelineTest brainE2EPipeline.cpp)
target_link_libraries(brainE2EPipelineTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2EPipeline COMMAND brainE2EPipelineTest)
brain_e2e_uses_brain_c(brainE2EPipeline)

# b. Golden determinism: one source and one pair of pinned digests, which
# every variant below must reproduce.
#
# brainE2EGolden runs against the libraries as this build made them (the
# build type's flags).
brain_e2e_executable(brainE2EGoldenTest brainE2EGolden.cpp)
target_link_libraries(brainE2EGoldenTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps)
add_test(NAME brainE2EGolden COMMAND brainE2EGoldenTest)

# The other variants compile every source of brainBinary, brainOps,
# brainCompile and brainRuntime into the test executable itself, at an
# optimisation level of their own, and link no brain library: the whole
# band is then compared across levels, not only the test's own code.
set(_brain_e2e_library_sources)
foreach(_library brainBinary brainOps brainCompile brainRuntime)
    get_target_property(_sources ${_library} SOURCES)
    get_target_property(_source_dir ${_library} SOURCE_DIR)
    foreach(_source IN LISTS _sources)
        cmake_path(ABSOLUTE_PATH _source BASE_DIRECTORY "${_source_dir}"
            OUTPUT_VARIABLE _absolute)
        list(APPEND _brain_e2e_library_sources "${_absolute}")
    endforeach()
endforeach()

# brain_e2e_golden_variant(<name> <compile options...>)
function(brain_e2e_golden_variant name)
    brain_e2e_executable(brainE2EGolden${name}Test
        brainE2EGolden.cpp ${_brain_e2e_library_sources})
    target_compile_options(brainE2EGolden${name}Test PRIVATE ${ARGN})
    target_link_libraries(brainE2EGolden${name}Test PRIVATE Threads::Threads)
    add_test(NAME brainE2EGolden${name} COMMAND brainE2EGolden${name}Test)
endfunction()

if (MSVC)
    # /O2 cannot be combined with the /RTC1 of a Debug configuration, so
    # there the optimised variant is built as the configuration says.
    brain_e2e_golden_variant(SourcesO0 /Od)
    brain_e2e_golden_variant(SourcesO2 $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    brain_e2e_golden_variant(SourcesO0 -O0)
    brain_e2e_golden_variant(SourcesO2 -O2)
    brain_e2e_golden_variant(SourcesO3 -O3)

    # With FMA instructions available to the compiler, a*b+c would be
    # contracted into one rounding unless -ffp-contract=off holds: this
    # variant proves the guard of cmake/brainFlags.cmake. x86-64 only. Its
    # main() is a separate file built without -mfma, which skips the test
    # (exit 77) on a CPU that has no FMA.
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag(-mfma USDBRAIN_COMPILER_HAS_MFMA)
    if (USDBRAIN_COMPILER_HAS_MFMA AND
        CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
        add_library(brainE2EGoldenFmaObjects OBJECT
            brainE2EGolden.cpp ${_brain_e2e_library_sources})
        brain_apply_flags(brainE2EGoldenFmaObjects)
        target_include_directories(brainE2EGoldenFmaObjects PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}")
        target_compile_options(brainE2EGoldenFmaObjects PRIVATE
            -O2 -ffp-contract=off -mfma)
        target_compile_definitions(brainE2EGoldenFmaObjects PRIVATE
            BRAIN_E2E_GOLDEN_MAIN=BrainE2EGoldenMain)
        target_link_libraries(brainE2EGoldenFmaObjects PRIVATE Threads::Threads)
        brain_e2e_executable(brainE2EGoldenFmaTest brainE2EGoldenFmaMain.cpp
            $<TARGET_OBJECTS:brainE2EGoldenFmaObjects>)
        target_link_libraries(brainE2EGoldenFmaTest PRIVATE Threads::Threads)
        add_test(NAME brainE2EGoldenFma COMMAND brainE2EGoldenFmaTest)
        set_tests_properties(brainE2EGoldenFma PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# The format 1 to 2 upgrade: the worked example as the format 1 tree wrote
# it, against what this tree compiles and against how that tree ran it.
brain_e2e_executable(brainE2EUpgradeTest brainE2EUpgrade.cpp)
target_link_libraries(brainE2EUpgradeTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps)
add_test(NAME brainE2EUpgrade COMMAND brainE2EUpgradeTest
    "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/example_v1.brainexec")

# Cross-library checks: what the compiler emits against what the runtime
# and the C API do with it.
brain_e2e_executable(brainE2ECrossCheckTest brainE2ECrossCheck.cpp)
target_link_libraries(brainE2ECrossCheckTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2ECrossCheck COMMAND brainE2ECrossCheckTest)
brain_e2e_uses_brain_c(brainE2ECrossCheck)

# The C API's lifetime and failure rules: minds destroyed before their
# bodies, an exception out of a tick, the size-stamped host struct.
brain_e2e_executable(brainE2ECApiSafetyTest brainE2ECApiSafety.cpp)
target_link_libraries(brainE2ECApiSafetyTest PRIVATE
    brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2ECApiSafety COMMAND brainE2ECApiSafetyTest)
brain_e2e_uses_brain_c(brainE2ECApiSafety)

# Threads whose first action is a compile or a create. Linked against the
# static C API so the whole program shares one op registry, the one the
# thread sanitizer watches.
brain_e2e_executable(brainE2EThreadsTest brainE2EThreads.cpp)
target_link_libraries(brainE2EThreadsTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c_static
    Threads::Threads)
add_test(NAME brainE2EThreads COMMAND brainE2EThreadsTest)

# Random brains with fixed seeds: whatever the compiler accepts must
# load, run and roll back identically through the runtime and the C API.
brain_e2e_executable(brainE2ERandomTest brainE2ERandom.cpp)
target_link_libraries(brainE2ERandomTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps brain_c)
add_test(NAME brainE2ERandom COMMAND brainE2ERandomTest)
brain_e2e_uses_brain_c(brainE2ERandom)

# Snapshot completeness for format 2: restored into a fresh brain, the
# blend brain goes on exactly as the straight run.
brain_e2e_executable(brainE2ESnapshotBlendTest brainE2ESnapshotBlend.cpp)
target_link_libraries(brainE2ESnapshotBlendTest PRIVATE
    brainCompile brainRuntime brainBinary brainOps)
add_test(NAME brainE2ESnapshotBlend COMMAND brainE2ESnapshotBlendTest)

# d. The C API from C99. The driver loads the example's .brainexec and the
# blend brain's, which a fixture test writes into the build tree first.
brain_e2e_executable(brainE2EWriteExample brainE2EWriteExample.cpp)
target_link_libraries(brainE2EWriteExample PRIVATE
    brainCompile brainBinary brainOps)
set(_brain_e2e_example "${CMAKE_CURRENT_BINARY_DIR}/example.brainexec")
set(_brain_e2e_blend "${CMAKE_CURRENT_BINARY_DIR}/blend.brainexec")
add_test(NAME brainE2EWriteExample
    COMMAND brainE2EWriteExample "${_brain_e2e_example}" "${_brain_e2e_blend}")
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
    COMMAND brainE2ECApiC99Test "${_brain_e2e_example}" "${_brain_e2e_blend}")
set_tests_properties(brainE2ECApiC99 PROPERTIES
    FIXTURES_REQUIRED brainE2EExample)
brain_e2e_uses_brain_c(brainE2ECApiC99)

# The trace API from C99, against the shared library: records the example,
# saves, streams, reads, verifies, resumes and diffs.
add_executable(brainE2ETraceCApiC99Test brainE2ETraceCApi.c)
brain_apply_flags(brainE2ETraceCApiC99Test)
target_link_libraries(brainE2ETraceCApiC99Test PRIVATE brain_c)
set_target_properties(brainE2ETraceCApiC99Test PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    LINKER_LANGUAGE C)
if (NOT MSVC)
    target_compile_options(brainE2ETraceCApiC99Test PRIVATE
        -Wpedantic -Wstrict-prototypes)
endif()
add_test(NAME brainE2ETraceCApiC99
    COMMAND brainE2ETraceCApiC99Test "${_brain_e2e_example}" "${CMAKE_CURRENT_BINARY_DIR}")
set_tests_properties(brainE2ETraceCApiC99 PROPERTIES
    FIXTURES_REQUIRED brainE2EExample)
brain_e2e_uses_brain_c(brainE2ETraceCApiC99)

# The same driver against the static library, linked as C++ so the
# standard library the archive needs comes along.
add_executable(brainE2ECApiStaticTest brainE2ECApi.c)
brain_apply_flags(brainE2ECApiStaticTest)
target_link_libraries(brainE2ECApiStaticTest PRIVATE brain_c_static)
set_target_properties(brainE2ECApiStaticTest PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    LINKER_LANGUAGE CXX)
add_test(NAME brainE2ECApiStatic
    COMMAND brainE2ECApiStaticTest "${_brain_e2e_example}" "${_brain_e2e_blend}")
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

# e. The rig bridge, brain_rig_c: its fixtures (the ball rig with published
# op outputs, a brain and a hardware bridge compiled against it), its C99
# driver linked to the library alone, and the same loop bit for bit
# against the C++ libraries.
if (TARGET brain_rig_c)
    set(_brain_rig_fixtures "${CMAKE_CURRENT_BINARY_DIR}/rigFixtures")
    file(MAKE_DIRECTORY "${_brain_rig_fixtures}")
    brain_e2e_executable(brainE2ERigFixtures brainE2ERigFixtures.cpp)
    target_link_libraries(brainE2ERigFixtures PRIVATE
        brainCompile brainBinary brainOps brainRig
        rigExec::rigExecRuntime rigExec::rigExecBuiltins)
    set_target_properties(brainE2ERigFixtures PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    add_test(NAME brainE2ERigFixtures
        COMMAND brainE2ERigFixtures "${PROJECT_SOURCE_DIR}" "${_brain_rig_fixtures}")
    set_tests_properties(brainE2ERigFixtures PROPERTIES
        FIXTURES_SETUP brainE2ERigFixtureFiles)

    add_executable(brainE2ERigCApiC99Test brainE2ERigCApi.c)
    brain_apply_flags(brainE2ERigCApiC99Test)
    target_link_libraries(brainE2ERigCApiC99Test PRIVATE brain_rig_c)
    set_target_properties(brainE2ERigCApiC99Test PROPERTIES
        C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
        LINKER_LANGUAGE C)
    if (NOT MSVC)
        target_compile_options(brainE2ERigCApiC99Test PRIVATE
            -Wpedantic -Wstrict-prototypes)
    endif()
    add_test(NAME brainE2ERigCApiC99
        COMMAND brainE2ERigCApiC99Test "${_brain_rig_fixtures}")
    set_tests_properties(brainE2ERigCApiC99 PROPERTIES
        FIXTURES_REQUIRED brainE2ERigFixtureFiles)

    brain_e2e_executable(brainE2ERigCApiCompareTest brainE2ERigCApiCompare.cpp)
    target_link_libraries(brainE2ERigCApiCompareTest PRIVATE
        brain_rig_c brainRuntime brainBinary brainOps brainRig
        rigExec::rigExecRuntime rigExec::rigExecBuiltins)
    set_target_properties(brainE2ERigCApiCompareTest PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    add_test(NAME brainE2ERigCApiCompare
        COMMAND brainE2ERigCApiCompareTest "${_brain_rig_fixtures}")
    set_tests_properties(brainE2ERigCApiCompare PROPERTIES
        FIXTURES_REQUIRED brainE2ERigFixtureFiles)
    if (WIN32)
        foreach(_test brainE2ERigFixtures brainE2ERigCApiC99 brainE2ERigCApiCompare)
            set_tests_properties(${_test} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${rigExec_LIBRARY_DIR};PATH=path_list_prepend:$<TARGET_FILE_DIR:brain_rig_c>")
        endforeach()
    endif()
endif()
