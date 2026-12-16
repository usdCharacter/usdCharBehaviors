# usdbrain_unity: the one native library the Unity package loads. It holds
# brain_c (linked in whole from usdBrain::brain_c_static) and brain_rig_c,
# the C shim over rigExecRuntime and brainRig, and exports their brain_*
# functions and nothing else. rigExec's shared libraries (rigExecBuiltins,
# rigExecOpCore) are loaded beside it: install puts them in the same
# directory and the library finds them there ($ORIGIN, @loader_path, or the
# DLL's own directory on Windows).
#
#   cmake -S "plugins/unity/native~" -B build/unity-native \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>" \
#         -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/unity-native --config Release
#   cmake --install build/unity-native --prefix <out>
cmake_minimum_required(VERSION 3.24)
project(usdbrain_unity VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_UNITY_CHECK_EXPORTS
       "Fail the build when the library exports a symbol outside brain_*" ON)

find_package(usdBrain CONFIG REQUIRED)
if (NOT usdBrain_WITH_RIGEXEC OR NOT TARGET usdBrain::brainRig)
    message(FATAL_ERROR
        "usdbrain_unity needs a usdBrain built with USDBRAIN_WITH_RIGEXEC=ON "
        "(usdBrain::brainRig)")
endif()
find_package(rigExec CONFIG REQUIRED)

add_library(usdbrain_unity SHARED brain_rig_c.cpp brain_rig_c.h)
# brain_rig_c.h includes brain_c.h: consumers see both.
get_target_property(_brain_includes usdBrain::brain_c_static
    INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(usdbrain_unity PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}> ${_brain_includes})
target_compile_definitions(usdbrain_unity PRIVATE BRAIN_RIG_C_BUILD)
# brain_c_static's objects are only pulled in when something references
# them; the whole archive goes in so every brain_* function is exported.
target_link_libraries(usdbrain_unity PRIVATE
    "$<LINK_LIBRARY:WHOLE_ARCHIVE,usdBrain::brain_c_static>"
    usdBrain::brainRig
    usdBrain::brainBinary
    rigExec::rigExecRuntime
    rigExec::rigExecBuiltins)
set_target_properties(usdbrain_unity PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
# P/Invoke looks for usdbrain_unity.dll on Windows, also under MinGW.
if (WIN32)
    set_target_properties(usdbrain_unity PROPERTIES PREFIX "")
endif()

if (MSVC)
    target_compile_options(usdbrain_unity PRIVATE /W4 /WX /fp:precise)
else()
    target_compile_options(usdbrain_unity PRIVATE
        -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math)
endif()

# The export list. brain_c_static is compiled without dllexport, so on
# Windows a .def file names every function of both headers; elsewhere the
# linker keeps brain_* and hides the rest (libstdc++'s template
# instantiations would otherwise leak out with default visibility).
if (WIN32)
    set(_def "${CMAKE_CURRENT_BINARY_DIR}/usdbrain_unity.def")
    set(_names "")
    foreach (_header IN ITEMS "${CMAKE_CURRENT_SOURCE_DIR}/brain_rig_c.h")
        file(READ "${_header}" _text)
        string(REGEX MATCHALL "BRAIN_C_CALL[ \t\r\n]+(brain_[a-z0-9_]+)\\(" _found "${_text}")
        list(APPEND _names ${_found})
    endforeach()
    find_file(USDBRAIN_UNITY_BRAIN_C_H brain_c.h PATHS ${_brain_includes}
        NO_DEFAULT_PATH)
    file(READ "${USDBRAIN_UNITY_BRAIN_C_H}" _text)
    string(REGEX MATCHALL "BRAIN_C_CALL[ \t\r\n]+(brain_[a-z0-9_]+)\\(" _found "${_text}")
    list(APPEND _names ${_found})
    set(_lines "EXPORTS\n")
    foreach (_entry IN LISTS _names)
        string(REGEX REPLACE "BRAIN_C_CALL[ \t\r\n]+(brain_[a-z0-9_]+)\\(" "\\1" _name "${_entry}")
        string(APPEND _lines "    ${_name}\n")
    endforeach()
    file(WRITE "${_def}" "${_lines}")
    target_sources(usdbrain_unity PRIVATE "${_def}")
elseif (APPLE)
    target_link_options(usdbrain_unity PRIVATE "LINKER:-exported_symbol,_brain_*")
    set_target_properties(usdbrain_unity PROPERTIES
        INSTALL_RPATH "@loader_path" BUILD_WITH_INSTALL_RPATH ON)
else()
    target_link_options(usdbrain_unity PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/usdbrain_unity.map"
        "LINKER:--no-undefined")
    set_property(TARGET usdbrain_unity APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/usdbrain_unity.map")
    set_target_properties(usdbrain_unity PROPERTIES
        INSTALL_RPATH "$ORIGIN" BUILD_RPATH "$ORIGIN" BUILD_WITH_INSTALL_RPATH ON)
endif()

if (USDBRAIN_UNITY_CHECK_EXPORTS AND UNIX)
    add_custom_command(TARGET usdbrain_unity POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            -DLIBRARY=$<TARGET_FILE:usdbrain_unity>
            -DNM=${CMAKE_NM}
            -DAPPLE=${APPLE}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/checkExports.cmake"
        VERBATIM)
endif()

# Copies rigExec's shared libraries next to the built library, so a test
# can load it from the build directory, and installs all of them together.
set(_rigexec_shared rigExec::rigExecBuiltins rigExec::rigExecOpCore)
foreach (_target IN LISTS _rigexec_shared)
    add_custom_command(TARGET usdbrain_unity POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:${_target}> $<TARGET_FILE_DIR:usdbrain_unity>
        VERBATIM)
endforeach()

include(GNUInstallDirs)
install(TARGETS usdbrain_unity
    RUNTIME DESTINATION .
    LIBRARY DESTINATION .)
install(FILES $<TARGET_FILE:rigExec::rigExecBuiltins>
              $<TARGET_FILE:rigExec::rigExecOpCore>
        DESTINATION .)
install(FILES brain_rig_c.h DESTINATION include)
