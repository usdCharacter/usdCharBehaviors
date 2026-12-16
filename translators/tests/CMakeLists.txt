# Tests of the translators. Unit tests are plain executables; the
# conformance tests are Python drivers (translators/tests/*.py) that run
# brainxlate, the brainRuntime reference runner and, for Godot, a headless
# Godot found through USDBRAIN_GODOT (a cache path, or the environment).

add_executable(brainxlateRefTrace refTrace.cpp)
brain_loader_apply_flags(brainxlateRefTrace)
target_link_libraries(brainxlateRefTrace PRIVATE brainTranslators brainLoader brainRuntime)
target_compile_definitions(brainxlateRefTrace PRIVATE
    "BRAINXLATE_SOURCE_PLUGIN_DIR=\"${BRAINLOADER_SCHEMA_PLUGIN_DIR}\"")
if (TARGET brainRig)
    set_target_properties(brainxlateRefTrace PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
endif()

add_executable(brainxlateCoreTest xlateCoreTest.cpp)
brain_loader_apply_flags(brainxlateCoreTest)
target_link_libraries(brainxlateCoreTest PRIVATE brainTranslators)
add_test(NAME brainxlateCore COMMAND brainxlateCoreTest)
set_tests_properties(brainxlateCore PROPERTIES LABELS "translators")

# The corpus: every entry of translators/corpus/corpus.json through every
# target, with the conformance comparison where the entry has an input.
find_package(Python3 COMPONENTS Interpreter)
set(USDBRAIN_GODOT "" CACHE FILEPATH
    "A headless-capable Godot 4 executable for the Godot translator's conformance tests (skipped without one)")
if (NOT USDBRAIN_GODOT AND DEFINED ENV{USDBRAIN_GODOT})
    set(USDBRAIN_GODOT "$ENV{USDBRAIN_GODOT}")
endif()
set(USDBRAIN_XLATE_TARGETS godot unity unreal omniverse CACHE STRING
    "The translators the corpus tests run")
if (Python3_Interpreter_FOUND)
    file(READ "${PROJECT_SOURCE_DIR}/translators/corpus/corpus.json" _corpus)
    string(JSON _count LENGTH "${_corpus}" entries)
    math(EXPR _last "${_count} - 1")
    foreach (_i RANGE ${_last})
        string(JSON _name GET "${_corpus}" entries ${_i} name)
        foreach (_target IN LISTS USDBRAIN_XLATE_TARGETS)
            add_test(NAME brainxlateCorpus_${_name}_${_target}
                COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/xlate_corpus.py"
                        --source-root "${PROJECT_SOURCE_DIR}"
                        --brainxlate "$<TARGET_FILE:brainxlate>"
                        --reftrace "$<TARGET_FILE:brainxlateRefTrace>"
                        --work "${CMAKE_CURRENT_BINARY_DIR}/work"
                        --entry ${_name} --target ${_target}
                        --godot "${USDBRAIN_GODOT}")
            set_tests_properties(brainxlateCorpus_${_name}_${_target} PROPERTIES
                SKIP_RETURN_CODE 77
                ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
                LABELS "translators")
        endforeach()
    endforeach()
endif()

# The Omniverse layer round trip over every corpus entry bound to a rig
# table (or to no rig).
add_executable(brainxlateOmniRoundTrip omniRoundTrip.cpp)
brain_loader_apply_flags(brainxlateOmniRoundTrip)
target_link_libraries(brainxlateOmniRoundTrip PRIVATE brainTranslators brainLoader)
target_compile_definitions(brainxlateOmniRoundTrip PRIVATE
    "BRAINXLATE_SOURCE_PLUGIN_DIR=\"${BRAINLOADER_SCHEMA_PLUGIN_DIR}\"")
if (TARGET brainRig)
    set_target_properties(brainxlateOmniRoundTrip PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
endif()
set(_omni_args "${PROJECT_SOURCE_DIR}/translators/omniverse/testdata/kit_style_graph.usda")
file(READ "${PROJECT_SOURCE_DIR}/translators/corpus/corpus.json" _corpus)
string(JSON _count LENGTH "${_corpus}" entries)
math(EXPR _last "${_count} - 1")
foreach (_i RANGE ${_last})
    string(JSON _stage GET "${_corpus}" entries ${_i} stage)
    string(JSON _brain GET "${_corpus}" entries ${_i} brain)
    string(JSON _table ERROR_VARIABLE _no_table GET "${_corpus}" entries ${_i} rigTable)
    string(JSON _rigexec ERROR_VARIABLE _no_rigexec GET "${_corpus}" entries ${_i} rigexec)
    if (_no_table)
        set(_table_arg "-")
    else()
        set(_table_arg "${PROJECT_SOURCE_DIR}/${_table}")
    endif()
    # An entry resolved against a .rigexec is left out.
    if (_no_rigexec)
        list(APPEND _omni_args "${PROJECT_SOURCE_DIR}/${_stage}" "${_brain}" "${_table_arg}")
    endif()
endforeach()
add_test(NAME brainxlateOmniRoundTrip COMMAND brainxlateOmniRoundTrip ${_omni_args})
set_tests_properties(brainxlateOmniRoundTrip PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0" LABELS "translators")

# Re-export onto a previous export: matched by brain:id, updated in place.
if (Python3_Interpreter_FOUND)
    foreach (_target IN LISTS USDBRAIN_XLATE_TARGETS)
        add_test(NAME brainxlateReexport_${_target}
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/xlate_reexport.py"
                    --source-root "${PROJECT_SOURCE_DIR}"
                    --brainxlate "$<TARGET_FILE:brainxlate>"
                    --work "${CMAKE_CURRENT_BINARY_DIR}/work"
                    --target ${_target})
        set_tests_properties(brainxlateReexport_${_target} PROPERTIES
            ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0" LABELS "translators")
    endforeach()
endif()

# Non-finite numbers are refused before any translator sees them.
if (Python3_Interpreter_FOUND)
    add_test(NAME brainxlateNonFinite
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/xlate_nonfinite.py"
                --source-root "${PROJECT_SOURCE_DIR}"
                --brainxlate "$<TARGET_FILE:brainxlate>"
                --work "${CMAKE_CURRENT_BINARY_DIR}/work")
    set_tests_properties(brainxlateNonFinite PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0" LABELS "translators")
    add_test(NAME brainxlateStrictHints
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/xlate_strict_hints.py"
                --source-root "${PROJECT_SOURCE_DIR}"
                --brainxlate "$<TARGET_FILE:brainxlate>"
                --work "${CMAKE_CURRENT_BINARY_DIR}/work")
    set_tests_properties(brainxlateStrictHints PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0" LABELS "translators")
endif()

# The Unity glue's C# against a stub of UnityEngine (skipped without .NET).
find_program(USDBRAIN_DOTNET dotnet)
add_test(NAME brainxlateUnityGlueCompiles
    COMMAND "${CMAKE_COMMAND}" "-DDOTNET=${USDBRAIN_DOTNET}"
            "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}/translators"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/csharp"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/compileUnityGlue.cmake")
set_tests_properties(brainxlateUnityGlueCompiles PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED" LABELS "translators")
