# brain_c: the stable C API over brainRuntime. The shared library exports
# only the BRAIN_C_API symbols; the brain libraries are linked in privately
# and stay hidden. brain_c_static is the same code for hosts that link
# statically (it defines BRAIN_C_STATIC for them).
add_library(brain_c SHARED brain_c.cpp)
brain_apply_flags(brain_c)
target_compile_definitions(brain_c PRIVATE BRAIN_C_BUILD)
target_link_libraries(brain_c PRIVATE brainRuntime brainRobot brainBinary brainOps)
set_target_properties(brain_c PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
# The static brain libraries are built with default visibility, and the
# standard library's templates are exported whatever the preset says:
# the linker is told the export list outright.
if (APPLE)
    target_link_options(brain_c PRIVATE "LINKER:-exported_symbol,_brain_*")
elseif (UNIX)
    target_link_options(brain_c PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/brain_c.map")
    set_property(TARGET brain_c APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/brain_c.map")
endif()

add_library(brain_c_static STATIC brain_c.cpp)
brain_apply_flags(brain_c_static)
target_compile_definitions(brain_c_static
    PRIVATE BRAIN_C_BUILD
    PUBLIC BRAIN_C_STATIC)
target_link_libraries(brain_c_static PRIVATE brainRuntime brainRobot brainBinary brainOps)
set_target_properties(brain_c_static PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if (USDBRAIN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
