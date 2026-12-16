# Tests of usdbrain_unreal and of the Unreal plugin's engine-independent core.
# They need a usdBrain source tree (USDBRAIN_SOURCE_DIR) for the shared test
# headers (tests/exampleBrain.h, tests/rigSupport.h) and the rig fixture.
if (NOT USDBRAIN_SOURCE_DIR OR NOT EXISTS "${USDBRAIN_SOURCE_DIR}/tests/exampleBrain.h")
    message(FATAL_ERROR
        "USDBRAIN_UNREAL_BUILD_TESTS needs USDBRAIN_SOURCE_DIR, a usdBrain source tree")
endif()

set(_core_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../UsdBrain/Source/UsdBrainRuntime/Private/Core")
file(GLOB _core_sources CONFIGURE_DEPENDS "${_core_dir}/*.cpp")
get_target_property(_brain_c_includes usdBrain::brain_c_static INTERFACE_INCLUDE_DIRECTORIES)

# The core, built as Unreal builds it: no exceptions, no RTTI, warnings as
# errors (Unreal's own warning set is stricter than -Wall about shadowing
# and conversions).
if (MSVC)
    set(_core_flags /W4 /WX /GR- /EHs-c- /D_HAS_EXCEPTIONS=0)
else()
    set(_core_flags -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror
                    -fno-exceptions -fno-rtti)
endif()
add_library(usdbrain_unreal_core STATIC ${_core_sources})
target_include_directories(usdbrain_unreal_core PUBLIC "${_core_dir}" ${_brain_c_includes})
target_compile_options(usdbrain_unreal_core PRIVATE ${_core_flags})

# The fixtures: the published ball rig, a brain authored against it, and
# the example brain. Written at test time, before every other test.
add_executable(brainRigFixtures fixtureGen.cpp)
target_include_directories(brainRigFixtures PRIVATE "${USDBRAIN_SOURCE_DIR}/tests")
target_link_libraries(brainRigFixtures PRIVATE
    usdBrain::brainCompile usdBrain::brainRig usdBrain::brainBinary
    rigExec::rigExecRuntime rigExec::rigExecBuiltins)
set(_fixtures "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
file(MAKE_DIRECTORY "${_fixtures}")
add_test(NAME unrealFixtures
    COMMAND brainRigFixtures "${USDBRAIN_SOURCE_DIR}" "${_fixtures}")
set_tests_properties(unrealFixtures PROPERTIES FIXTURES_SETUP unrealFixtureFiles)

add_executable(testUnrealCore testCore.cpp)
target_link_libraries(testUnrealCore PRIVATE usdbrain_unreal_core)
target_compile_options(testUnrealCore PRIVATE ${_core_flags})
add_test(NAME unrealCore COMMAND testUnrealCore)

# The shim through its C API, compared with the C++ libraries run directly.
add_executable(testUnrealShim testShim.cpp)
target_link_libraries(testUnrealShim PRIVATE
    usdbrain_unreal usdbrain_unreal_core
    usdBrain::brainRuntime usdBrain::brainRig usdBrain::brainBinary
    rigExec::rigExecRuntime rigExec::rigExecBuiltins)
target_compile_options(testUnrealShim PRIVATE ${USDBRAIN_UNREAL_WARNINGS})
add_test(NAME unrealShim COMMAND testUnrealShim "${_fixtures}")
set_tests_properties(unrealShim PROPERTIES FIXTURES_REQUIRED unrealFixtureFiles)

# The pose handoff, under ThreadSanitizer where the compiler has it.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS -fsanitize=thread)
set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=thread)
check_cxx_source_compiles("int main() { return 0; }" USDBRAIN_UNREAL_HAVE_TSAN)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
add_executable(testUnrealPoseHandoff testPoseHandoff.cpp
    "${_core_dir}/BrainCorePoseHandoff.cpp" "${_core_dir}/BrainCoreMath.cpp")
target_include_directories(testUnrealPoseHandoff PRIVATE "${_core_dir}")
find_package(Threads REQUIRED)
target_link_libraries(testUnrealPoseHandoff PRIVATE Threads::Threads)
target_compile_options(testUnrealPoseHandoff PRIVATE ${_core_flags})
if (USDBRAIN_UNREAL_HAVE_TSAN)
    target_compile_options(testUnrealPoseHandoff PRIVATE -fsanitize=thread -g)
    target_link_options(testUnrealPoseHandoff PRIVATE -fsanitize=thread)
endif()
add_test(NAME unrealPoseHandoff COMMAND testUnrealPoseHandoff)
set_tests_properties(unrealPoseHandoff PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")

# What the shared library exports: brain_* only.
if (UNIX)
    add_test(NAME unrealExports
        COMMAND "${CMAKE_COMMAND}" "-DLIBRARY=$<TARGET_FILE:usdbrain_unreal>"
                "-DHEADERS=${_brain_c_includes}/brain_c.h|${CMAKE_CURRENT_SOURCE_DIR}/../include/brain_rig.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/checkExports.cmake")
endif()
