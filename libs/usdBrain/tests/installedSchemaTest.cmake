# Installs the usdBrainSchema component of a build tree into a scratch prefix
# and runs the schema registry test against the installed plugin, so the
# install rules and the relocatable plugInfo.json are exercised.
#
#   cmake -DBUILD_DIR=<build dir> -DSCRATCH=<dir> -DPYTHON=<python>
#         -DTEST_DIR=<libs/usdBrain/tests> -DPLUGIN_DIR=<plugin/usdBrain>
#         [-DCONFIG=<config>] -P installedSchemaTest.cmake
cmake_minimum_required(VERSION 3.20)

foreach (_arg BUILD_DIR SCRATCH PYTHON TEST_DIR PLUGIN_DIR)
    if (NOT DEFINED ${_arg})
        message(FATAL_ERROR "installedSchemaTest.cmake needs -D${_arg}=...")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
set(_config "")
if (CONFIG)
    set(_config --config "${CONFIG}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" ${_config}
            --component usdBrainSchema --prefix "${SCRATCH}"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _output)
if (NOT _result EQUAL 0)
    message(FATAL_ERROR "installing the usdBrainSchema component failed:\n${_output}")
endif()

set(_resources "${SCRATCH}/${PLUGIN_DIR}/resources")
foreach (_file plugInfo.json generatedSchema.usda usdBrain/schema.usda)
    if (NOT EXISTS "${_resources}/${_file}")
        message(FATAL_ERROR "the install has no ${PLUGIN_DIR}/resources/${_file}")
    endif()
endforeach()
set(_validator "${SCRATCH}/${PLUGIN_DIR}/python/usdBrainValidate.py")
if (NOT EXISTS "${_validator}")
    message(FATAL_ERROR "the install has no ${PLUGIN_DIR}/python/usdBrainValidate.py")
endif()
file(GLOB_RECURSE _examples "${SCRATCH}/share/usdBrain/examples/*.usda")
list(LENGTH _examples _count)
if (_count LESS 4)
    message(FATAL_ERROR "the install has ${_count} example layers under share/usdBrain/examples")
endif()

# The registry test, against the installed plugin only.
set(ENV{PXR_PLUGINPATH_NAME} "${_resources}")
set(ENV{USDBRAIN_RESOURCES_DIR} "${_resources}")
set(ENV{USDBRAIN_PYTHON_DIR} "${SCRATCH}/${PLUGIN_DIR}/python")
set(ENV{USDBRAIN_EXAMPLES_DIR} "${SCRATCH}/share/usdBrain/examples")
execute_process(
    COMMAND "${PYTHON}" "${TEST_DIR}/testUsdBrainSchemaRegistry.py"
    RESULT_VARIABLE _result)
if (NOT _result EQUAL 0)
    message(FATAL_ERROR "the schema registry test failed against the installed plugin")
endif()

# The installed validator finds the installed plugin by itself, and the
# installed examples validate.
unset(ENV{PXR_PLUGINPATH_NAME})
execute_process(
    COMMAND "${PYTHON}" "${_validator}" --strict --quiet
            "${SCRATCH}/share/usdBrain/examples/hero/hero_brain.usda"
            "${SCRATCH}/share/usdBrain/examples/hero/hero_dcc.usda"
            "${SCRATCH}/share/usdBrain/examples/guard/guard.usda"
            "${SCRATCH}/share/usdBrain/examples/robot/g1_safety.usda"
    RESULT_VARIABLE _result)
if (NOT _result EQUAL 0)
    message(FATAL_ERROR "the installed validator rejected the installed examples")
endif()
message(STATUS "usdBrain schema plugin installs and registers from ${_resources}")
