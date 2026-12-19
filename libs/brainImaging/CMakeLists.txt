# brainImaging: brains under Hydra 2.0, upstream of usdRig's rigExec imaging
# chain (brainImaging.h, docs/dcc.md "Under Hydra"). An OpenUSD plugin: a
# keyless UsdImaging API schema adapter for BrainRoot prims and an
# HdSceneIndexPlugin that rigExec's chain applies to its own input.
#
# Added by the root under USDBRAIN_WITH_RIGEXEC_USD, next to brainScene, when
# the OpenUSD package has its imaging libraries. Links nothing of rigExec's
# imaging: the two meet on Hydra names only. Its test needs rigExec's
# rigExecImaging plugin at run time (rigExec_PLUGINPATHS).
#
# Installed layout (register with
# PXR_PLUGINPATH_NAME=<prefix>/plugin/brainImaging/resources):
#   <prefix>/plugin/brainImaging/<library>
#   <prefix>/plugin/brainImaging/resources/plugInfo.json

if (NOT TARGET usdImaging OR NOT TARGET hd)
    message(STATUS "usdBrain: no brainImaging (the OpenUSD package at "
                   "'${pxr_DIR}' has no usdImaging or hd target)")
    return()
endif()

add_library(brainImaging SHARED
    adapter.cpp
    inputSceneIndex.cpp
    sceneIndexPlugin.cpp)
target_include_directories(brainImaging PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/libs>)
target_link_libraries(brainImaging
    PUBLIC brainScene usdImaging hd usd sdf tf vt
    PRIVATE plug)
set_target_properties(brainImaging PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    BUILD_RPATH "${rigExec_LIBRARY_DIR};${rigExec_USD_INSTALL_DIR}/lib")
brain_loader_apply_flags(brainImaging)

# plugInfo.json: the build tree's names the built library by its absolute
# path, the installed one by its file name beside it.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/resources/plugInfo.json.in"
    _brainImaging_pluginfo)
# file(READ adds no dependency: an edit to the template has to reconfigure.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/plugInfo.json.in")
set(BRAIN_IMAGING_PLUGIN_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/plugin/brainImaging/resources"
    CACHE INTERNAL "The brainImaging plugin directory of the build tree")
string(REPLACE "@BRAIN_IMAGING_LIBRARY_PATH@" "$<TARGET_FILE:brainImaging>"
    _brainImaging_build_pluginfo "${_brainImaging_pluginfo}")
file(GENERATE OUTPUT "${BRAIN_IMAGING_PLUGIN_DIR}/plugInfo.json"
    CONTENT "${_brainImaging_build_pluginfo}")
string(REPLACE "@BRAIN_IMAGING_LIBRARY_PATH@" "$<TARGET_FILE_NAME:brainImaging>"
    _brainImaging_install_pluginfo "${_brainImaging_pluginfo}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/install/plugInfo.json"
    CONTENT "${_brainImaging_install_pluginfo}")

if (USDBRAIN_INSTALL)
    set(_brainImaging_plugin "plugin/brainImaging")
    install(TARGETS brainImaging
        LIBRARY DESTINATION "${_brainImaging_plugin}"
        RUNTIME DESTINATION "${_brainImaging_plugin}")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/install/plugInfo.json"
        DESTINATION "${_brainImaging_plugin}/resources")
endif()

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
