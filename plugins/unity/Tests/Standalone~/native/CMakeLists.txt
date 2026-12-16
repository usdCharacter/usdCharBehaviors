# The native half of the Unity package's standalone tests: the staged
# library (native~, the usdBrain package's brain_rig_c), the fixture
# writer with its C++ reference run, and the C reference run. Test-only.
#
#   cmake -S "plugins/unity/Tests/Standalone~/native" -B <build> \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>" \
#         -DUSDBRAIN_SOURCE_DIR=<the usdBrain source tree the prefix was built from> \
#         -DCMAKE_BUILD_TYPE=Release
cmake_minimum_required(VERSION 3.24)
project(usdbrain_unity_tests LANGUAGES C CXX)

set(USDBRAIN_SOURCE_DIR "" CACHE PATH
    "The usdBrain source tree the installed prefix was built from (its tests/ headers)")
if (NOT EXISTS "${USDBRAIN_SOURCE_DIR}/tests/exampleBrain.h")
    message(FATAL_ERROR "Set USDBRAIN_SOURCE_DIR to a usdBrain source tree")
endif()

find_package(usdBrain CONFIG REQUIRED)
find_package(rigExec CONFIG REQUIRED)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../native~" usdbrain_unity)

add_executable(brainUnityFixtures brainUnityFixtures.cpp)
target_include_directories(brainUnityFixtures PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${USDBRAIN_SOURCE_DIR}/tests")
target_link_libraries(brainUnityFixtures PRIVATE
    usdBrain::brainCompile usdBrain::brainRig usdBrain::brainRuntime
    usdBrain::brainBinary usdBrain::brainOps
    rigExec::rigExecRuntime rigExec::rigExecBuiltins)
target_compile_options(brainUnityFixtures PRIVATE -Wall -Wextra -Werror)
set_target_properties(brainUnityFixtures PROPERTIES
    BUILD_RPATH "${USDBRAIN_UNITY_LIB_DIR}")
add_dependencies(brainUnityFixtures usdbrain_unity)

# The C reference links the package's library alone, from the staged folder.
add_executable(brainUnityReference brainUnityReference.c)
set_target_properties(brainUnityReference PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    BUILD_RPATH "${USDBRAIN_UNITY_LIB_DIR}"
    SKIP_BUILD_RPATH OFF)
target_include_directories(brainUnityReference PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(brainUnityReference PRIVATE usdBrain::brain_rig_c)
target_compile_options(brainUnityReference PRIVATE -Wall -Wextra -Werror -pedantic)
add_dependencies(brainUnityReference usdbrain_unity)
