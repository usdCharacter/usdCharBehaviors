# brainLoader: the USD-bound scene walk. Reads the prims under a BrainRoot
# and fills brain::BrainDesc; resolves rig targets through a RigResolver.
# Added by the root only under USDBRAIN_WITH_USD, after find_package(pxr).
#
# This library is on the USD side of the boundary: it is not part of the
# USD-free band, is not scanned by cmake/checkNoUsdHeaders.cmake and must
# never be linked into brain_c.
set(_brainLoader_sources
    brains.cpp
    descText.cpp
    loader.cpp
    rigResolver.cpp)
set(_brainLoader_has_rigexec OFF)
if (TARGET brainRig)
    # RigexecResolver, over an opened .rigexec.
    list(APPEND _brainLoader_sources rigexecResolver.cpp)
    set(_brainLoader_has_rigexec ON)
endif()

add_library(brainLoader STATIC ${_brainLoader_sources})
target_include_directories(brainLoader PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/libs>)
target_link_libraries(brainLoader
    PUBLIC brainCompile brainBinary brainOps usd usdGeom sdf tf vt gf
    PRIVATE plug js)
if (_brainLoader_has_rigexec)
    target_link_libraries(brainLoader
        PUBLIC brainRig rigExec::rigExecRuntime
        PRIVATE rigExec::rigExecBuiltins)
    target_compile_definitions(brainLoader PUBLIC BRAINLOADER_HAS_RIGEXEC=1)
endif()

# Flags for a target that includes OpenUSD headers: this code's own
# warnings on, OpenUSD's deprecated-header #warning off, and never -Werror
# (OpenUSD's headers are not warning-free on every compiler).
function(brain_loader_apply_flags target)
    if (MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wno-deprecated)
        target_compile_definitions(${target} PRIVATE
            $<$<NOT:$<CONFIG:Release,MinSizeRel>>:_GLIBCXX_ASSERTIONS>)
    endif()
endfunction()
brain_loader_apply_flags(brainLoader)

# The schema plugin of this checkout, for tests and as brainc's fallback.
set(BRAINLOADER_SCHEMA_PLUGIN_DIR
    "${PROJECT_SOURCE_DIR}/libs/usdBrain/resources"
    CACHE INTERNAL "The usdBrain schema plugin directory of the source tree")

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
