# brain_c: the stable C API over brainRuntime, with the debugger
# recordings of brain_trace_c.h (brainTrace). The shared library exports
# only the BRAIN_C_API symbols; the brain libraries are linked in privately
# and stay hidden. brain_c_static is the same code for hosts that link
# statically (it defines BRAIN_C_STATIC for them).
#
# With rigExec, brain_rig_c is the library engines link: brain_c.h and
# brain_rig_c.h (the rig bridge) in one shared library, with brainRig,
# brainRigOps and rigExec's static runtime inside. rigExec's two shared
# libraries (rigExecBuiltins, rigExecOpCore) stay separate files beside it.
# brain_rig_c_static is the same for a C++ host that links statically.

# brain_api_has answers from the names the headers declare, extracted at
# configure time with the extraction the symbol and coverage checks use.
include("${PROJECT_SOURCE_DIR}/cmake/brainCApiFunctions.cmake")
function(brain_c_write_names header out)
    brain_c_api_functions("${header}" _names)
    set(_text "")
    foreach(_name IN LISTS _names)
        string(APPEND _text "        \"${_name}\",\n")
    endforeach()
    file(CONFIGURE OUTPUT "${out}" CONTENT "${_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
endfunction()
set(BRAIN_C_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
brain_c_write_names("${CMAKE_CURRENT_SOURCE_DIR}/brain_c.h"
    "${BRAIN_C_GENERATED_DIR}/brain_c_functions.inc")
brain_c_write_names("${CMAKE_CURRENT_SOURCE_DIR}/brain_rig_c.h"
    "${BRAIN_C_GENERATED_DIR}/brain_rig_c_functions.inc")
brain_c_write_names("${CMAKE_CURRENT_SOURCE_DIR}/brain_trace_c.h"
    "${BRAIN_C_GENERATED_DIR}/brain_trace_c_functions.inc")

# brain_capi_library(<target> SHARED|STATIC [RIG])
function(brain_capi_library target kind)
    cmake_parse_arguments(_arg "RIG" "" "" ${ARGN})
    set(_sources brain_c.cpp brain_trace_c.cpp)
    if (_arg_RIG)
        list(APPEND _sources brain_rig_c.cpp)
    endif()
    add_library(${target} ${kind} ${_sources})
    brain_apply_flags(${target})
    target_include_directories(${target}
        PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
               "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
        PRIVATE "${BRAIN_C_GENERATED_DIR}")
    target_compile_definitions(${target} PRIVATE BRAIN_C_BUILD)
    if (kind STREQUAL "STATIC")
        target_compile_definitions(${target} PUBLIC BRAIN_C_STATIC)
    endif()
    target_link_libraries(${target} PRIVATE brainTrace brainRuntime brainRobot brainBinary brainOps)
    if (_arg_RIG)
        target_compile_definitions(${target} PRIVATE BRAIN_C_WITH_RIG)
        target_link_libraries(${target} PRIVATE
            brainRig brainRigOps rigExec::rigExecRuntime rigExec::rigExecBuiltins)
    endif()
    set_target_properties(${target} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    if (NOT kind STREQUAL "SHARED")
        return()
    endif()
    # The static brain libraries are built with default visibility, and
    # the standard library's templates are exported whatever the preset
    # says: the linker is told the export list outright.
    if (APPLE)
        target_link_options(${target} PRIVATE "LINKER:-exported_symbol,_brain_*")
    elseif (UNIX)
        set(_map "${CMAKE_CURRENT_SOURCE_DIR}/${target}.map")
        target_link_options(${target} PRIVATE "LINKER:--version-script=${_map}")
        # Clang's sanitizers leave their runtime out of shared libraries.
        if (NOT USDBRAIN_SANITIZE)
            target_link_options(${target} PRIVATE "LINKER:--no-undefined")
        endif()
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_map}")
    endif()
endfunction()

include(GNUInstallDirs)

brain_capi_library(brain_c SHARED)
set_target_properties(brain_c PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
brain_capi_library(brain_c_static STATIC)

if (TARGET brainRig AND TARGET brainRigOps)
    brain_capi_library(brain_rig_c SHARED RIG)
    # One plain file per platform (brain_rig_c.dll, libbrain_rig_c.so,
    # libbrain_rig_c.dylib) with no version symlinks: engines stage and
    # load one file, and check brain_api_version at run time instead.
    # rigExec's shared libraries are found beside it.
    if (WIN32)
        set_target_properties(brain_rig_c PROPERTIES PREFIX "")
    elseif (APPLE)
        set_target_properties(brain_rig_c PROPERTIES
            BUILD_RPATH "${rigExec_LIBRARY_DIR}"
            INSTALL_RPATH "@loader_path")
    else()
        set_target_properties(brain_rig_c PROPERTIES
            BUILD_RPATH "${rigExec_LIBRARY_DIR}"
            INSTALL_RPATH "$ORIGIN")
    endif()
    brain_capi_library(brain_rig_c_static STATIC RIG)
    # A static consumer links what the archive references itself.
    target_link_libraries(brain_rig_c_static INTERFACE
        rigExec::rigExecRuntime rigExec::rigExecBuiltins rigExec::rigExecOpCore)
endif()

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
