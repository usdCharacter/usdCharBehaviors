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

# A directory joins the build once it has a CMakeLists.txt.
function(brain_add_subdirectory dir)
    if (EXISTS "${PROJECT_SOURCE_DIR}/${dir}/CMakeLists.txt")
        add_subdirectory(${dir})
    endif()
endfunction()

brain_add_subdirectory(libs/brainBinary)
brain_add_subdirectory(libs/brainOps)
brain_add_subdirectory(libs/brainCompile)
brain_add_subdirectory(libs/brainRuntime)
brain_add_subdirectory(capi)

if (USDBRAIN_WITH_RIGEXEC)
    find_package(rigExec CONFIG REQUIRED)
    brain_add_subdirectory(libs/brainRig)
endif()

if (USDBRAIN_BUILD_TESTS)
    brain_add_subdirectory(tests)
endif()
