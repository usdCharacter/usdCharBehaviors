# usdbrain_unreal: the one native library the Unreal plugin loads.
#
# brain_c (static) and brain_rig, a C shim over rigExecRuntime and brainRig,
# linked into one shared library that exports only brain_* symbols. It is
# built here, with the platform's own toolchain and rigExec's exact-FP
# flags, never by Unreal Build Tool: the plugin includes brain_c.h and
# brain_rig.h and calls C only, so no C++ ABI, allocator, exception or RTTI
# setting crosses into the engine.
#
#   cmake -S plugins/unreal/Native -B build/unreal-native \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-sdk>" \
#         -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/unreal-native --config Release
#   cmake --install build/unreal-native --config Release \
#         --prefix plugins/unreal/UsdBrain
#
# The install step stages the headers, the import library and the shared
# libraries (usdbrain_unreal plus rigExecBuiltins and rigExecOpCore) where
# Source/ThirdParty/UsdBrainNative/UsdBrainNative.Build.cs looks for them.
cmake_minimum_required(VERSION 3.26)
project(usdbrain_unreal VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_UNREAL_BUILD_TESTS
       "Build the tests of the shim and of the plugin's engine-independent core" OFF)
set(USDBRAIN_SOURCE_DIR "" CACHE PATH
    "A usdBrain source tree (tests only: their shared headers and the rig fixture)")
set(USDBRAIN_UNREAL_PLATFORM "" CACHE STRING
    "Unreal platform folder to stage into (Win64, Linux, LinuxArm64, Mac); empty picks the host's")

find_package(usdBrain CONFIG REQUIRED)
if (NOT usdBrain_WITH_RIGEXEC OR NOT TARGET usdBrain::brainRig)
    message(FATAL_ERROR
        "usdbrain_unreal needs a usdBrain package built with USDBRAIN_WITH_RIGEXEC=ON")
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

if (MSVC)
    set(USDBRAIN_UNREAL_WARNINGS /W4)
    # rigExec's fidelity rule: no contraction, no fast math.
    set(USDBRAIN_UNREAL_FP /fp:precise)
else()
    set(USDBRAIN_UNREAL_WARNINGS -Wall -Wextra -Wshadow)
    set(USDBRAIN_UNREAL_FP -fno-fast-math -ffp-contract=off)
endif()

# --- The library ---------------------------------------------------------------
add_library(usdbrain_unreal SHARED src/brain_rig.cpp)
# Consumers see brain_c.h without BRAIN_C_STATIC: on Windows they import
# the functions from this DLL.
get_target_property(_brain_c_includes usdBrain::brain_c_static INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(usdbrain_unreal PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${_brain_c_includes}>")
target_compile_definitions(usdbrain_unreal PRIVATE BRAIN_RIG_BUILD BRAIN_C_STATIC)
target_compile_options(usdbrain_unreal PRIVATE ${USDBRAIN_UNREAL_WARNINGS} ${USDBRAIN_UNREAL_FP})
# brain_c_static is linked whole so every brain_* function is in the
# library, whether or not the shim calls it.
target_link_libraries(usdbrain_unreal
    PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,usdBrain::brain_c_static>"
            usdBrain::brainRig usdBrain::brainBinary
            rigExec::rigExecRuntime rigExec::rigExecBuiltins)
# No VERSION / SOVERSION: the engine stages and loads one plain file
# (usdbrain_unreal.dll, libusdbrain_unreal.so, libusdbrain_unreal.dylib),
# with no symlink chain to carry through packaging.
set_target_properties(usdbrain_unreal PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

# Exports: brain_* (brain_c and brain_rig_*) and nothing else.
if (WIN32)
    # brain_c_static declares its functions without dllexport, so the list
    # comes from the two headers.
    set(_brain_def "${CMAKE_CURRENT_BINARY_DIR}/usdbrain_unreal.def")
    get_target_property(_brain_includes usdBrain::brain_c_static INTERFACE_INCLUDE_DIRECTORIES)
    find_file(USDBRAIN_C_HEADER brain_c.h PATHS ${_brain_includes} NO_DEFAULT_PATH)
    add_custom_command(OUTPUT "${_brain_def}"
        COMMAND "${CMAKE_COMMAND}" "-DOUT=${_brain_def}"
                "-DHEADERS=${USDBRAIN_C_HEADER}|${CMAKE_CURRENT_SOURCE_DIR}/include/brain_rig.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/writeDef.cmake"
        DEPENDS "${USDBRAIN_C_HEADER}" "${CMAKE_CURRENT_SOURCE_DIR}/include/brain_rig.h"
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/writeDef.cmake"
        COMMENT "usdbrain_unreal: export list"
        VERBATIM)
    target_sources(usdbrain_unreal PRIVATE "${_brain_def}")
elseif (APPLE)
    target_link_options(usdbrain_unreal PRIVATE "LINKER:-exported_symbol,_brain_*")
    set_target_properties(usdbrain_unreal PROPERTIES
        INSTALL_RPATH "@loader_path" BUILD_WITH_INSTALL_RPATH OFF)
else()
    target_link_options(usdbrain_unreal PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/usdbrain_unreal.map"
        "LINKER:--no-undefined")
    set_property(TARGET usdbrain_unreal APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/usdbrain_unreal.map")
    set_target_properties(usdbrain_unreal PROPERTIES INSTALL_RPATH "$ORIGIN")
endif()

# --- Staging into the plugin ------------------------------------------------------
# Install with --prefix <path to plugins/unreal/UsdBrain>.
set(_brain_third_party "Source/ThirdParty/UsdBrainNative")
set(_brain_binaries "Binaries/ThirdParty/UsdBrainNative/${USDBRAIN_UNREAL_PLATFORM}")
find_file(USDBRAIN_C_HEADER_INSTALL brain_c.h PATHS ${_brain_c_includes} NO_DEFAULT_PATH)
install(FILES include/brain_rig.h "${USDBRAIN_C_HEADER_INSTALL}"
    DESTINATION "${_brain_third_party}/include")
install(TARGETS usdbrain_unreal
    RUNTIME DESTINATION "${_brain_binaries}"
    LIBRARY DESTINATION "${_brain_binaries}"
    ARCHIVE DESTINATION "${_brain_third_party}/lib/${USDBRAIN_UNREAL_PLATFORM}")
# rigExec's two shared libraries, which usdbrain_unreal needs at run time.
foreach (_brain_dep rigExec::rigExecBuiltins rigExec::rigExecOpCore)
    if (TARGET ${_brain_dep})
        install(FILES "$<TARGET_FILE:${_brain_dep}>" DESTINATION "${_brain_binaries}")
    endif()
endforeach()

if (USDBRAIN_UNREAL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
