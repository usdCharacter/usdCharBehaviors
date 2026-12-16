cmake_minimum_required(VERSION 3.26)
project(usdBrain VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_BUILD_TESTS "Build the usdBrain tests" ON)
option(USDBRAIN_WITH_RIGEXEC
       "Build brainRig, the adapter over the USD-free rigExecRuntime" ON)

# The USD-free band. None of these may include an OpenUSD header;
# cmake/checkNoUsdHeaders.cmake fails the build on one.
include(cmake/brainFlags.cmake)

if (USDBRAIN_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(libs/brainBinary)
add_subdirectory(libs/brainOps)
add_subdirectory(libs/brainCompile)
add_subdirectory(libs/brainRuntime)
add_subdirectory(capi)

if (USDBRAIN_WITH_RIGEXEC)
    find_package(rigExec CONFIG REQUIRED)
    add_subdirectory(libs/brainRig)
endif()

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
