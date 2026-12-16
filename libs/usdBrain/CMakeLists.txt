# usdBrain: the USD schema plugin of the brain layer.
#
# A codeless schema library: nothing is compiled. OpenUSD needs only the
# checked-in resources/plugInfo.json and resources/generatedSchema.usda,
# which libs/usdBrain/generate.sh writes from schema.usda with usdGenSchema.
#
# Installed layout (register with PXR_PLUGINPATH_NAME=<prefix>/plugin/usdBrain/resources):
#   <prefix>/plugin/usdBrain/resources/plugInfo.json
#   <prefix>/plugin/usdBrain/resources/generatedSchema.usda
#   <prefix>/plugin/usdBrain/resources/usdBrain/schema.usda
#   <prefix>/plugin/usdBrain/python/usdBrainValidate.py
#   <prefix>/share/usdBrain/examples/...
#
# Nothing here needs OpenUSD at build time. A Python interpreter that can
# import `pxr` (pip install usd-core) enables the tests, and with jinja2 the
# usdBrainSchemaGenerate target and the generated-files test.
#
# Works on its own or from the root project; the root's options are honoured
# when they are set and default to ON when they are not.

if (NOT DEFINED USDBRAIN_BUILD_TESTS)
    set(USDBRAIN_BUILD_TESTS ON)
endif()
if (NOT DEFINED USDBRAIN_INSTALL)
    set(USDBRAIN_INSTALL ON)
endif()
set(USDBRAIN_INSTALL_PLUGINDIR "plugin" CACHE STRING
    "Install directory of OpenUSD plugins, relative to the prefix")
set(USDBRAIN_PYTHON_EXECUTABLE "" CACHE FILEPATH
    "Python with OpenUSD's pxr module, for the schema tests and regeneration (default: the first python3 found)")

set(_usdBrain_dir "${CMAKE_CURRENT_SOURCE_DIR}")
set(_usdBrain_resources "${_usdBrain_dir}/resources")
set(_usdBrain_examples "${_usdBrain_dir}/../../examples")
set(_usdBrain_plugin_dir "${USDBRAIN_INSTALL_PLUGINDIR}/usdBrain")

foreach (_file plugInfo.json generatedSchema.usda usdBrain/schema.usda)
    if (NOT EXISTS "${_usdBrain_resources}/${_file}")
        message(FATAL_ERROR
            "libs/usdBrain/resources/${_file} is missing. It is a checked-in "
            "generated file; run libs/usdBrain/generate.sh to write it.")
    endif()
endforeach()

# --- Install -----------------------------------------------------------------
if (USDBRAIN_INSTALL)
    install(FILES
        "${_usdBrain_resources}/plugInfo.json"
        "${_usdBrain_resources}/generatedSchema.usda"
        DESTINATION "${_usdBrain_plugin_dir}/resources"
        COMPONENT usdBrainSchema)
    install(FILES "${_usdBrain_resources}/usdBrain/schema.usda"
        DESTINATION "${_usdBrain_plugin_dir}/resources/usdBrain"
        COMPONENT usdBrainSchema)
    install(PROGRAMS "${_usdBrain_dir}/python/usdBrainValidate.py"
        DESTINATION "${_usdBrain_plugin_dir}/python"
        COMPONENT usdBrainSchema)
    if (IS_DIRECTORY "${_usdBrain_examples}")
        install(DIRECTORY "${_usdBrain_examples}/"
            DESTINATION "share/usdBrain/examples"
            COMPONENT usdBrainSchema
            FILES_MATCHING PATTERN "*.usda")
    endif()
endif()

# --- Python with pxr ---------------------------------------------------------
# Probed on every configure, never cached: the interpreter's packages change
# without CMake noticing.
set(_usdBrain_python "${USDBRAIN_PYTHON_EXECUTABLE}")
if (NOT _usdBrain_python)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if (Python3_Interpreter_FOUND)
        set(_usdBrain_python "${Python3_EXECUTABLE}")
    endif()
endif()
set(_usdBrain_have_pxr FALSE)
set(_usdBrain_have_generator FALSE)
if (_usdBrain_python)
    execute_process(
        COMMAND "${_usdBrain_python}" -c "from pxr import Plug, Sdf, Tf, Usd, UsdGeom"
        RESULT_VARIABLE _usdBrain_result OUTPUT_QUIET ERROR_QUIET)
    if (_usdBrain_result EQUAL 0)
        set(_usdBrain_have_pxr TRUE)
        # usdGenSchema: inside the pxr package (usd-core) or on PATH, and
        # it needs jinja2.
        execute_process(
            COMMAND "${_usdBrain_python}" -c
"import os, shutil, sys, jinja2, pxr.Usd
ok = os.path.isfile(os.path.join(os.path.dirname(pxr.Usd.__file__), 'usdGenSchema.py')) or shutil.which('usdGenSchema')
sys.exit(0 if ok else 1)"
            RESULT_VARIABLE _usdBrain_result OUTPUT_QUIET ERROR_QUIET)
        if (_usdBrain_result EQUAL 0)
            set(_usdBrain_have_generator TRUE)
        endif()
    endif()
endif()

if (_usdBrain_have_pxr)
    message(STATUS "usdBrain schemas: Python with pxr at ${_usdBrain_python}")
else()
    message(STATUS "usdBrain schemas: no Python with OpenUSD's pxr module, so "
                   "the usdBrainSchema tests are not registered (pip install "
                   "usd-core jinja2, or set USDBRAIN_PYTHON_EXECUTABLE)")
endif()

# --- Regeneration ------------------------------------------------------------
# Rewrites the checked-in files in the source tree; never part of ALL.
if (_usdBrain_have_generator)
    add_custom_target(usdBrainSchemaGenerate
        COMMAND "${_usdBrain_python}" "${_usdBrain_dir}/python/usdBrainGenerate.py"
        WORKING_DIRECTORY "${_usdBrain_dir}"
        COMMENT "usdBrain: regenerating resources/ and the README reference from schema.usda"
        VERBATIM)
elseif (_usdBrain_have_pxr)
    message(STATUS "usdBrain schemas: no usdGenSchema or no jinja2, so the "
                   "usdBrainSchemaGenerate target and the "
                   "usdBrainSchemaGenerated test are not available")
endif()

# --- Tests -------------------------------------------------------------------
if (USDBRAIN_BUILD_TESTS AND _usdBrain_have_pxr)
    set(_usdBrain_test_env
        "PXR_PLUGINPATH_NAME=${_usdBrain_resources}"
        "USDBRAIN_RESOURCES_DIR=${_usdBrain_resources}"
        "USDBRAIN_PYTHON_DIR=${_usdBrain_dir}/python"
        "USDBRAIN_EXAMPLES_DIR=${_usdBrain_examples}"
        "PYTHONDONTWRITEBYTECODE=1")

    function(usdbrain_add_schema_test name script)
        add_test(NAME ${name}
            COMMAND "${_usdBrain_python}" "${_usdBrain_dir}/tests/${script}")
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "${_usdBrain_test_env}"
            LABELS "usdBrainSchema")
    endfunction()

    # (a) the plugin registers; every type and property of the spec.
    usdbrain_add_schema_test(usdBrainSchemaRegistry testUsdBrainSchemaRegistry.py)
    # (b) the example layers compose and validate.
    usdbrain_add_schema_test(usdBrainSchemaExamples testUsdBrainExamples.py)
    # (d) the validator catches misspellings, bad tokens and the rest.
    usdbrain_add_schema_test(usdBrainSchemaValidateNegative testUsdBrainValidateNegative.py)
    # (c) the checked-in generated files are current.
    if (_usdBrain_have_generator)
        usdbrain_add_schema_test(usdBrainSchemaGenerated testUsdBrainGenerated.py)
    endif()

    # The validator as authors run it.
    add_test(NAME usdBrainSchemaValidateCli
        COMMAND "${_usdBrain_python}" "${_usdBrain_dir}/python/usdBrainValidate.py"
            --strict
            "${_usdBrain_examples}/hero/hero_brain.usda"
            "${_usdBrain_examples}/hero/hero_dcc.usda"
            "${_usdBrain_examples}/hero/hero_blend.usda"
            "${_usdBrain_examples}/guard/guard.usda"
            "${_usdBrain_examples}/robot/g1_safety.usda"
            "${_usdBrain_examples}/ball/ball_brain.usda"
            "${_usdBrain_examples}/ik/ik_brain.usda"
            "${_usdBrain_examples}/layers/layers_brain.usda")
    set_tests_properties(usdBrainSchemaValidateCli PROPERTIES
        ENVIRONMENT "${_usdBrain_test_env}" LABELS "usdBrainSchema")
    add_test(NAME usdBrainSchemaValidateCliProfile
        COMMAND "${_usdBrain_python}" "${_usdBrain_dir}/python/usdBrainValidate.py"
            --strict --base "${_usdBrain_examples}/hero/hero_brain.usda"
            "${_usdBrain_examples}/hero/hero_pad_profile.usda")
    set_tests_properties(usdBrainSchemaValidateCliProfile PROPERTIES
        ENVIRONMENT "${_usdBrain_test_env}" LABELS "usdBrainSchema")
    add_test(NAME usdBrainSchemaValidateCliHints
        COMMAND "${_usdBrain_python}" "${_usdBrain_dir}/python/usdBrainValidate.py"
            --strict --base "${_usdBrain_examples}/hero/hero_brain.usda"
            "${_usdBrain_examples}/hero/hero_engine_hints.usda")
    set_tests_properties(usdBrainSchemaValidateCliHints PROPERTIES
        ENVIRONMENT "${_usdBrain_test_env}" LABELS "usdBrainSchema")

    # The install rules: the component alone, into a scratch prefix.
    if (USDBRAIN_INSTALL)
        add_test(NAME usdBrainSchemaInstall
            COMMAND "${CMAKE_COMMAND}"
                "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
                "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/usdBrainSchemaInstall"
                "-DPYTHON=${_usdBrain_python}"
                "-DTEST_DIR=${_usdBrain_dir}/tests"
                "-DPLUGIN_DIR=${_usdBrain_plugin_dir}"
                "-DCONFIG=$<CONFIG>"
                -P "${_usdBrain_dir}/tests/installedSchemaTest.cmake")
        set_tests_properties(usdBrainSchemaInstall PROPERTIES
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" LABELS "usdBrainSchema")
    endif()
endif()
