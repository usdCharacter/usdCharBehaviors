# The Unreal plugin's native side: stages the usdBrain package's brain_rig_c
# library (brain_c.h and the rig bridge brain_rig_c.h in one shared
# library) and rigExec's two shared libraries into the plugin, and builds
# the tests of the plugin's engine-independent core against it. Nothing
# here compiles the library: it is the package's, built and tested in the
# usdBrain repository (docs/c-api.md, "The rig bridge"). The plugin
# includes brain_c.h and brain_rig_c.h and calls C only, so no C++ ABI,
# allocator, exception or RTTI setting crosses into the engine.
#
#   cmake -S plugins/unreal/Native -B build/unreal-native \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-sdk>" \
#         -DCMAKE_BUILD_TYPE=Release
#   cmake --install build/unreal-native --prefix plugins/unreal/UsdBrain
#
# The install step stages the headers, the import library and the shared
# libraries (brain_rig_c plus rigExecBuiltins and rigExecOpCore) where
# Source/ThirdParty/UsdBrainNative/UsdBrainNative.Build.cs looks for them.
cmake_minimum_required(VERSION 3.26)
project(usdbrain_unreal VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_UNREAL_BUILD_TESTS
       "Build the tests of the plugin's engine-independent core and its use of brain_rig_c" OFF)
set(USDBRAIN_SOURCE_DIR "" CACHE PATH
    "A usdBrain source tree (tests only: the fixture writer and the rig fixture)")
set(USDBRAIN_UNREAL_PLATFORM "" CACHE STRING
    "Unreal platform folder to stage into (Win64, Linux, LinuxArm64, Mac); empty picks the host's")

find_package(usdBrain CONFIG REQUIRED)
if (NOT TARGET usdBrain::brain_rig_c)
    message(FATAL_ERROR
        "the Unreal plugin needs usdBrain::brain_rig_c: a usdBrain package built "
        "with USDBRAIN_WITH_RIGEXEC=ON")
endif()
find_package(rigExec CONFIG REQUIRED)

if (NOT USDBRAIN_UNREAL_PLATFORM)
    if (WIN32)
        set(USDBRAIN_UNREAL_PLATFORM Win64)
    elseif (APPLE)
        set(USDBRAIN_UNREAL_PLATFORM Mac)
    elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        set(USDBRAIN_UNREAL_PLATFORM LinuxArm64)
    else()
        set(USDBRAIN_UNREAL_PLATFORM Linux)
    endif()
endif()

# --- Staging into the plugin ------------------------------------------------------
# Install with --prefix <path to plugins/unreal/UsdBrain>.
get_target_property(_brain_includes usdBrain::brain_rig_c INTERFACE_INCLUDE_DIRECTORIES)
find_file(USDBRAIN_C_HEADER brain_c.h PATHS ${_brain_includes} NO_DEFAULT_PATH)
find_file(USDBRAIN_RIG_C_HEADER brain_rig_c.h PATHS ${_brain_includes} NO_DEFAULT_PATH)
if (NOT USDBRAIN_C_HEADER OR NOT USDBRAIN_RIG_C_HEADER)
    message(FATAL_ERROR "brain_c.h and brain_rig_c.h were not found in ${_brain_includes}")
endif()
set(_brain_third_party "Source/ThirdParty/UsdBrainNative")
set(_brain_binaries "Binaries/ThirdParty/UsdBrainNative/${USDBRAIN_UNREAL_PLATFORM}")
install(FILES "${USDBRAIN_C_HEADER}" "${USDBRAIN_RIG_C_HEADER}"
    DESTINATION "${_brain_third_party}/include")
install(FILES "$<TARGET_FILE:usdBrain::brain_rig_c>"
              "$<TARGET_FILE:rigExec::rigExecBuiltins>"
              "$<TARGET_FILE:rigExec::rigExecOpCore>"
    DESTINATION "${_brain_binaries}")
if (WIN32)
    install(FILES "$<TARGET_LINKER_FILE:usdBrain::brain_rig_c>"
        DESTINATION "${_brain_third_party}/lib/${USDBRAIN_UNREAL_PLATFORM}")
endif()

if (USDBRAIN_UNREAL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
