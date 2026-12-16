# translators/: phase 2 of the design, the exporters that write an
# engine's own assets from an authored brain (Omniverse Action Graph and
# Animation Graph, Godot, Unity, Unreal) behind one interface,
# BrainTranslator. USD-bound: added by the root only under
# USDBRAIN_WITH_USD, after brainLoader. Not part of the USD-free band and
# never linked into brain_c.

# The engine-side template files, embedded into the library.
set(_xlate_templates
    godot/usdbrain_glue.gd
    godot/usdbrain_input.gd
    godot/usdbrain_movement.gd)
foreach (_extra
         unity/UsdBrainAnimatorGlue.cs
         unreal/import_usdbrain.py)
    get_filename_component(_d "${_extra}" DIRECTORY)
    get_filename_component(_f "${_extra}" NAME)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_d}/templates/${_f}")
        list(APPEND _xlate_templates ${_extra})
    endif()
endforeach()
set(_xlate_template_files "")
foreach (_name IN LISTS _xlate_templates)
    get_filename_component(_d "${_name}" DIRECTORY)
    get_filename_component(_f "${_name}" NAME)
    list(APPEND _xlate_template_files
         "${CMAKE_CURRENT_SOURCE_DIR}/${_d}/templates/${_f}")
endforeach()
set(_xlate_embedded "${CMAKE_CURRENT_BINARY_DIR}/embeddedTemplates.cpp")
string(REPLACE ";" "," _xlate_names "${_xlate_templates}")
add_custom_command(
    OUTPUT "${_xlate_embedded}"
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DOUTPUT=${_xlate_embedded}"
            "-DNAMES=${_xlate_names}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embedTemplates.cmake"
    DEPENDS ${_xlate_template_files}
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embedTemplates.cmake"
    COMMENT "Embedding the translators' engine-side templates"
    VERBATIM)

add_library(brainTranslators STATIC
    core/conventions.cpp
    core/json.cpp
    core/portable.cpp
    core/rigLimit.cpp
    core/targets.cpp
    core/translator.cpp
    godot/godotTranslator.cpp
    omniverse/omniverseTranslator.cpp
    omniverse/omniverseReader.cpp
    unity/unityTranslator.cpp
    unreal/unrealTranslator.cpp
    usd/contextReader.cpp
    "${_xlate_embedded}")
target_include_directories(brainTranslators PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/libs>)
target_link_libraries(brainTranslators
    PUBLIC brainLoader brainCompile brainOps usd sdf tf vt gf usdGeom)
brain_loader_apply_flags(brainTranslators)

# The command-line tool.
add_executable(brainxlate tool/main.cpp)
brain_loader_apply_flags(brainxlate)
target_link_libraries(brainxlate PRIVATE brainTranslators brainLoader usd sdf tf arch)
target_compile_definitions(brainxlate PRIVATE
    "BRAINXLATE_SOURCE_PLUGIN_DIR=\"${BRAINLOADER_SCHEMA_PLUGIN_DIR}\"")
if (TARGET brainRig)
    set_target_properties(brainxlate PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
endif()
if (USDBRAIN_INSTALL)
    include(GNUInstallDirs)
    install(TARGETS brainxlate RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
