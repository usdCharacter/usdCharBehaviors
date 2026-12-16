cmake_minimum_required(VERSION 3.22)
project(usdBrainGodot VERSION 0.1.0 LANGUAGES C CXX)

# The Godot plugin of usdBrain: a GDExtension over brain_c and the rig
# bridge brain_rig_c (usdBrain::brain_rig_c_static, linked statically: the
# rig code the Unity and Unreal plugins call through the shared library).
# It is built on its own, against an installed usdBrain package and the
# rigExec SDK:
#
#   cmake -S plugins/godot -B <build> \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>"
#
# Targets:
#   usdbrain_godot_core   engine-independent core (no Godot header)
#   usdbrain              the GDExtension, written into the addon folder
#   usdbrain_godot_tests  unit tests of the core (USDBRAIN_GODOT_BUILD_TESTS)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_GODOT_BUILD_EXTENSION "Build the GDExtension (needs godot-cpp)" ON)
option(USDBRAIN_GODOT_BUILD_TESTS "Build the core's unit tests" OFF)
option(USDBRAIN_GODOT_WITH_EDITOR
       "Compile the editor import plugins into the extension" ON)
set(GODOT_CPP_DIR "" CACHE PATH
    "A godot-cpp checkout to build against; empty fetches USDBRAIN_GODOT_CPP_TAG")
set(USDBRAIN_GODOT_CPP_TAG "10.0.1-stable" CACHE STRING
    "The godot-cpp tag fetched when GODOT_CPP_DIR is empty")
set(USDBRAIN_GODOT_API_VERSION "4.7" CACHE STRING
    "The Godot API the extension targets (godot-cpp GODOTCPP_API_VERSION)")
set(USDBRAIN_GODOT_ADDON_DIR "${CMAKE_BINARY_DIR}/addons/usdbrain" CACHE PATH
    "Where the addon folder (usdbrain.gdextension, plugin.cfg, bin/) is assembled")
set(USDBRAIN_GODOT_USE_BUILD_PROFILE ON CACHE BOOL
    "Generate only the Godot classes the plugin uses (build_profile.json)")

find_package(usdBrain CONFIG REQUIRED)
find_package(rigExec CONFIG REQUIRED)
if (NOT TARGET usdBrain::brain_rig_c_static)
    message(FATAL_ERROR
        "the usdBrain package has no brain_rig_c_static target: build it with "
        "USDBRAIN_WITH_RIGEXEC=ON")
endif()

# brain_c.h may gain callbacks and lookups (brain_host only grows at its
# end). What this copy of the header has is detected, so the plugin builds
# against the first API version and uses the later additions when present.
include(CheckCXXSourceCompiles)
get_target_property(_brain_c_includes usdBrain::brain_rig_c_static INTERFACE_INCLUDE_DIRECTORIES)
set(CMAKE_REQUIRED_INCLUDES ${_brain_c_includes})
set(CMAKE_REQUIRED_DEFINITIONS -DBRAIN_C_STATIC)
# Compile only: the checks are about declarations, not about linking.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles("
#include \"brain_c.h\"
int main() { return int(brain_api_version()); }"
    USDBRAIN_GODOT_HAS_BRAIN_C)
if (NOT USDBRAIN_GODOT_HAS_BRAIN_C)
    message(FATAL_ERROR "brain_c.h was not usable from ${_brain_c_includes}")
endif()
check_cxx_source_compiles("
#include \"brain_c.h\"
int main() { brain_host h; h.drag_released = 0; return 0; }"
    USDBRAIN_GODOT_HAS_DRAG_RELEASED)
check_cxx_source_compiles("
#include \"brain_c.h\"
int main() { return brain_program_output_clip_length(0, 0) == 0.0 ? 0 : 1; }"
    USDBRAIN_GODOT_HAS_CLIP_LENGTH)
check_cxx_source_compiles("
#include \"brain_c.h\"
int main() { return int(brain_program_manip_commit(0)) +
                    int(brain_program_manip_layer_input(0)) +
                    brain_program_manip_pause_while_held(0); }"
    USDBRAIN_GODOT_HAS_MANIP_INFO)
check_cxx_source_compiles("
#include \"brain_c.h\"
int main() { brain_value v; return brain_get_last_rig_write(0, 0, &v); }"
    USDBRAIN_GODOT_HAS_LAST_RIG_WRITE)
unset(CMAKE_REQUIRED_INCLUDES)
unset(CMAKE_REQUIRED_DEFINITIONS)
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
set(USDBRAIN_GODOT_API_DEFINES "")
foreach (_feature DRAG_RELEASED CLIP_LENGTH MANIP_INFO LAST_RIG_WRITE)
    if (USDBRAIN_GODOT_HAS_${_feature})
        list(APPEND USDBRAIN_GODOT_API_DEFINES USDBRAIN_GODOT_HAS_${_feature}=1)
    endif()
endforeach()

if (MSVC)
    set(USDBRAIN_GODOT_WARNINGS /W4)
    set(USDBRAIN_GODOT_EXACT_FP /fp:precise)
else()
    set(USDBRAIN_GODOT_WARNINGS -Wall -Wextra)
    set(USDBRAIN_GODOT_EXACT_FP -fno-fast-math -ffp-contract=off)
endif()

# --- Core: plain C++, no Godot header ---------------------------------------
add_library(usdbrain_godot_core STATIC
    src/core/fixed_step.cpp
    src/core/xform.cpp
    src/core/values.cpp
    src/core/program_info.cpp
    src/core/rig_runtime.cpp
    src/core/input_bindings.cpp
    src/core/character_core.cpp)
target_include_directories(usdbrain_godot_core PUBLIC src)
target_compile_definitions(usdbrain_godot_core PUBLIC ${USDBRAIN_GODOT_API_DEFINES})
target_compile_options(usdbrain_godot_core PRIVATE
    ${USDBRAIN_GODOT_WARNINGS} ${USDBRAIN_GODOT_EXACT_FP})
# brain_rig_c_static brings brain_c, brainRig's TapReader and rigExec's
# static runtime, and links rigExecBuiltins and rigExecOpCore.
target_link_libraries(usdbrain_godot_core PUBLIC usdBrain::brain_rig_c_static)

# The shared rigExec libraries the extension loads beside itself.
set(USDBRAIN_GODOT_RUNTIME_LIBS rigExec::rigExecOpCore rigExec::rigExecBuiltins)

if (USDBRAIN_GODOT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if (NOT USDBRAIN_GODOT_BUILD_EXTENSION)
    return()
endif()

# --- godot-cpp ----------------------------------------------------------------
set(GODOTCPP_API_VERSION "${USDBRAIN_GODOT_API_VERSION}" CACHE STRING "" FORCE)
# godot-cpp's headers are not -Wextra clean; include them as system headers
# so the warnings left are the plugin's own.
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "" FORCE)
if (USDBRAIN_GODOT_USE_BUILD_PROFILE)
    set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/build_profile.json"
        CACHE PATH "" FORCE)
endif()
if (GODOT_CPP_DIR)
    add_subdirectory("${GODOT_CPP_DIR}" godot-cpp EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(godot-cpp
        GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
        GIT_TAG ${USDBRAIN_GODOT_CPP_TAG}
        GIT_SHALLOW TRUE)
    FetchContent_GetProperties(godot-cpp)
    if (NOT godot-cpp_POPULATED)
        FetchContent_Populate(godot-cpp)
        add_subdirectory(${godot-cpp_SOURCE_DIR} ${godot-cpp_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
endif()

# --- The extension ------------------------------------------------------------
set(USDBRAIN_GODOT_SOURCES
    src/godot/register_types.cpp
    src/godot/variant_convert.cpp
    src/godot/brain_program.cpp
    src/godot/rig_program.cpp
    src/godot/brain_loaders.cpp
    src/godot/brain_character.cpp
    src/godot/brain_pose_modifier.cpp)
if (USDBRAIN_GODOT_WITH_EDITOR)
    list(APPEND USDBRAIN_GODOT_SOURCES src/godot/brain_import_plugins.cpp)
endif()

add_library(usdbrain SHARED ${USDBRAIN_GODOT_SOURCES})
target_link_libraries(usdbrain PRIVATE godot-cpp usdbrain_godot_core)
target_compile_options(usdbrain PRIVATE ${USDBRAIN_GODOT_WARNINGS})
if (USDBRAIN_GODOT_WITH_EDITOR)
    target_compile_definitions(usdbrain PRIVATE USDBRAIN_GODOT_EDITOR=1)
endif()

get_target_property(USDBRAIN_GODOT_TARGET godot-cpp GODOTCPP_TARGET)
if (USDBRAIN_GODOT_TARGET MATCHES "editor|template_debug")
    file(GLOB USDBRAIN_GODOT_DOC_XML CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/*.xml")
    if (USDBRAIN_GODOT_DOC_XML)
        # godot-cpp's doc generator runs in this directory's scope.
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        target_doc_sources(usdbrain "${USDBRAIN_GODOT_DOC_XML}")
    endif()
endif()

get_target_property(USDBRAIN_GODOT_SUFFIX godot-cpp GODOTCPP_SUFFIX)
set(USDBRAIN_GODOT_BIN "${USDBRAIN_GODOT_ADDON_DIR}/bin")
set_target_properties(usdbrain PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    PREFIX "lib"
    OUTPUT_NAME "usdbrain${USDBRAIN_GODOT_SUFFIX}"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${USDBRAIN_GODOT_BIN}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${USDBRAIN_GODOT_BIN}>"
    PDB_OUTPUT_DIRECTORY "$<1:${USDBRAIN_GODOT_BIN}>"
    BUILD_RPATH_USE_ORIGIN ON
    BUILD_WITH_INSTALL_RPATH ON
    INSTALL_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@loader_path,$ORIGIN>")
if (UNIX AND NOT APPLE)
    # Only the entry symbol leaves the library: brain_c's and rigExec's
    # static code stays private to it.
    target_link_options(usdbrain PRIVATE "LINKER:--exclude-libs,ALL")
endif()

# The addon's text files, then the shared rigExec libraries beside the
# extension so that $ORIGIN (or the DLL's own folder) finds them.
foreach (_file usdbrain.gdextension plugin.cfg plugin.gd)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/addons/usdbrain/${_file}"
                   "${USDBRAIN_GODOT_ADDON_DIR}/${_file}" COPYONLY)
endforeach()
foreach (_lib IN LISTS USDBRAIN_GODOT_RUNTIME_LIBS)
    add_custom_command(TARGET usdbrain POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${_lib}>" "${USDBRAIN_GODOT_BIN}/"
        VERBATIM)
endforeach()

install(DIRECTORY "${USDBRAIN_GODOT_ADDON_DIR}" DESTINATION addons
        USE_SOURCE_PERMISSIONS)

# The headless smoke test: needs the unit tests' fixtures and a Godot 4.7+
# binary (GODOT_EXECUTABLE).
set(GODOT_EXECUTABLE "" CACHE FILEPATH "A Godot 4.7+ binary for the headless smoke test")
if (USDBRAIN_GODOT_BUILD_TESTS AND GODOT_EXECUTABLE)
    add_test(NAME godotHeadless
        COMMAND ${CMAKE_COMMAND}
            -DGODOT=${GODOT_EXECUTABLE}
            -DADDON_DIR=${USDBRAIN_GODOT_ADDON_DIR}
            -DPROJECT_SRC=${CMAKE_CURRENT_SOURCE_DIR}/test_project
            -DFIXTURE_DIR=${USDBRAIN_GODOT_FIXTURE_DIR}
            -DWORK_DIR=${CMAKE_BINARY_DIR}/godot_test_project
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/runGodotTest.cmake)
    set_tests_properties(godotHeadless PROPERTIES FIXTURES_REQUIRED godotFixtures)
endif()
