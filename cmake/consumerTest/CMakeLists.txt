# A consumer of the installed usdBrain package, as an engine plugin would be.
# bin/test_install.sh installs usdBrain to a scratch prefix, then configures,
# builds and runs this project against it. Not part of the usdBrain build.
#
#   cmake -S cmake/consumerTest -B <dir> -DCMAKE_PREFIX_PATH=<usdBrain prefix>[;<rigExec prefix>]
#         -DEXPECT_FORMAT_VERSION=<n> -DEXPECT_C_API_VERSION=<n>
cmake_minimum_required(VERSION 3.26)
project(usdBrainConsumerTest LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(usdBrain CONFIG REQUIRED)
message(STATUS "usdBrain ${usdBrain_VERSION}: .brainexec format "
               "${usdBrain_FORMAT_VERSION}, C API ${usdBrain_C_API_VERSION}, "
               "rigExec: ${usdBrain_WITH_RIGEXEC} ${usdBrain_RIGEXEC_VERSION} "
               "(.rigexec ${usdBrain_RIGEXEC_FORMAT_VERSION}, registry ABI "
               "${usdBrain_RIGEXEC_REGISTRY_ABI_VERSION})")

foreach (_var usdBrain_FORMAT_VERSION usdBrain_C_API_VERSION)
    if (NOT ${_var} MATCHES "^[0-9]+$")
        message(FATAL_ERROR "${_var} is '${${_var}}', not a number")
    endif()
endforeach()
# What the package says must be what the caller read from the headers.
if (DEFINED EXPECT_FORMAT_VERSION AND
    NOT usdBrain_FORMAT_VERSION STREQUAL EXPECT_FORMAT_VERSION)
    message(FATAL_ERROR "usdBrain_FORMAT_VERSION is ${usdBrain_FORMAT_VERSION}, "
                        "expected ${EXPECT_FORMAT_VERSION}")
endif()
if (DEFINED EXPECT_C_API_VERSION AND
    NOT usdBrain_C_API_VERSION STREQUAL EXPECT_C_API_VERSION)
    message(FATAL_ERROR "usdBrain_C_API_VERSION is ${usdBrain_C_API_VERSION}, "
                        "expected ${EXPECT_C_API_VERSION}")
endif()
if (usdBrain_WITH_RIGEXEC)
    foreach (_var usdBrain_RIGEXEC_VERSION usdBrain_RIGEXEC_FORMAT_VERSION
                  usdBrain_RIGEXEC_REGISTRY_ABI_VERSION)
        if ("${${_var}}" STREQUAL "")
            message(FATAL_ERROR "${_var} is empty in a package built with rigExec")
        endif()
    endforeach()
endif()

enable_testing()
set(_definitions
    EXPECT_FORMAT_VERSION=${usdBrain_FORMAT_VERSION}
    EXPECT_C_API_VERSION=${usdBrain_C_API_VERSION})

# A C program through the shared C API.
if (TARGET usdBrain::brain_c)
    add_executable(consumerC consumer.c)
    target_link_libraries(consumerC PRIVATE usdBrain::brain_c)
    target_compile_definitions(consumerC PRIVATE ${_definitions})
    add_test(NAME consumerC COMMAND consumerC)
    if (WIN32)
        # No rpath on Windows: the DLL comes from PATH.
        set_tests_properties(consumerC PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:usdBrain::brain_c>")
    endif()
else()
    message(STATUS "usdBrain::brain_c is not in this package; consumerC is left out")
endif()

# The same C program against the static C API (the C++ runtime comes in
# through the link language of the static libraries).
if (TARGET usdBrain::brain_c_static)
    add_executable(consumerCStatic consumer.c)
    target_link_libraries(consumerCStatic PRIVATE usdBrain::brain_c_static)
    target_compile_definitions(consumerCStatic PRIVATE ${_definitions})
    set_target_properties(consumerCStatic PROPERTIES LINKER_LANGUAGE CXX)
    add_test(NAME consumerCStatic COMMAND consumerCStatic)
endif()

# A C++ program against the static libraries.
add_executable(consumerCpp consumer.cpp)
target_link_libraries(consumerCpp PRIVATE
    usdBrain::brainCompile usdBrain::brainRuntime usdBrain::brainRobot)
target_compile_definitions(consumerCpp PRIVATE ${_definitions})
set(_brainexec "${CMAKE_CURRENT_BINARY_DIR}/consumer.brainexec")
add_test(NAME consumerCpp COMMAND consumerCpp "${_brainexec}")
set_tests_properties(consumerCpp PROPERTIES FIXTURES_SETUP consumerBrainexec)

# brainTrace: record, save to memory, read back and verify.
if (TARGET usdBrain::brainTrace)
    add_executable(consumerTrace consumerTrace.cpp)
    target_link_libraries(consumerTrace PRIVATE
        usdBrain::brainTrace usdBrain::brainCompile usdBrain::brainRuntime)
    add_test(NAME consumerTrace COMMAND consumerTrace)
    set_tests_properties(consumerTrace PROPERTIES
        PASS_REGULAR_EXPRESSION "ticks verified")
endif()

# The engine loop of docs/c-api.md: the example is extracted from the page,
# compiled as C against the shared C API, and run on the .brainexec that
# consumerCpp wrote, so the documented code is code that builds and runs.
set(_doc "${CMAKE_CURRENT_SOURCE_DIR}/../../docs/c-api.md")
if (TARGET usdBrain::brain_c AND EXISTS "${_doc}")
    file(READ "${_doc}" _page)
    set(_begin "<!-- BEGIN EXAMPLE engineLoop.c -->")
    set(_end "<!-- END EXAMPLE engineLoop.c -->")
    string(FIND "${_page}" "${_begin}" _b)
    string(FIND "${_page}" "${_end}" _e)
    if (_b EQUAL -1 OR _e EQUAL -1 OR _e LESS _b)
        message(FATAL_ERROR "${_doc} lacks the engineLoop.c example markers")
    endif()
    string(LENGTH "${_begin}" _beginLength)
    math(EXPR _from "${_b} + ${_beginLength}")
    math(EXPR _length "${_e} - ${_from}")
    string(SUBSTRING "${_page}" ${_from} ${_length} _code)
    # Drop the Markdown code fence around it.
    string(REGEX REPLACE "^[ \t\r\n]*```c[ \t\r]*\n" "" _code "${_code}")
    string(REGEX REPLACE "\n```[ \t\r\n]*$" "\n" _code "${_code}")
    if (_code MATCHES "```")
        message(FATAL_ERROR "the engineLoop.c example of ${_doc} is not one ```c block")
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/engineLoop.c" "${_code}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_doc}")

    add_executable(engineLoop "${CMAKE_CURRENT_BINARY_DIR}/engineLoop.c")
    target_link_libraries(engineLoop PRIVATE usdBrain::brain_c)
    if (NOT MSVC)
        target_compile_options(engineLoop PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME engineLoop COMMAND engineLoop "${_brainexec}" in)
    set_tests_properties(engineLoop PROPERTIES
        FIXTURES_REQUIRED consumerBrainexec
        PASS_REGULAR_EXPRESSION "ran [1-9][0-9]* ticks")
    if (WIN32)
        set_tests_properties(engineLoop PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:usdBrain::brain_c>")
    endif()
endif()

# brainRig, when the package has it: the header and the link line resolve.
if (TARGET usdBrain::brainRig)
    add_executable(consumerRig consumerRig.cpp)
    target_link_libraries(consumerRig PRIVATE
        usdBrain::brainRig usdBrain::brainRuntime)
    target_compile_definitions(consumerRig PRIVATE
        EXPECT_RIGEXEC_FORMAT_VERSION=${usdBrain_RIGEXEC_FORMAT_VERSION}
        EXPECT_RIGEXEC_REGISTRY_ABI_VERSION=${usdBrain_RIGEXEC_REGISTRY_ABI_VERSION})
    if (TARGET usdBrain::brainRigOps)
        target_link_libraries(consumerRig PRIVATE usdBrain::brainRigOps)
        target_compile_definitions(consumerRig PRIVATE HAVE_BRAIN_RIG_OPS)
    endif()
    set_target_properties(consumerRig PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    add_test(NAME consumerRig COMMAND consumerRig)
    if (WIN32)
        set_tests_properties(consumerRig PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${rigExec_LIBRARY_DIR}")
    endif()
endif()

# The rig bridge, as an engine links it: brain_rig_c alone, loading the
# rigExec libraries installed beside it.
if (TARGET usdBrain::brain_rig_c)
    if (NOT usdBrain_RIG_C_API_VERSION MATCHES "^[0-9]+$")
        message(FATAL_ERROR "usdBrain_RIG_C_API_VERSION is '${usdBrain_RIG_C_API_VERSION}'")
    endif()
    add_executable(consumerRigC consumerRigC.c)
    target_link_libraries(consumerRigC PRIVATE usdBrain::brain_rig_c)
    target_compile_definitions(consumerRigC PRIVATE ${_definitions}
        EXPECT_RIGEXEC_FORMAT_VERSION=${usdBrain_RIGEXEC_FORMAT_VERSION})
    set_target_properties(consumerRigC PROPERTIES C_STANDARD 99)
    add_test(NAME consumerRigC COMMAND consumerRigC
        "${CMAKE_CURRENT_SOURCE_DIR}/../../libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec")
    set_tests_properties(consumerRigC PROPERTIES
        PASS_REGULAR_EXPRESSION "opened a rig of [1-9][0-9]* joints")
    if (WIN32)
        set_tests_properties(consumerRigC PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:usdBrain::brain_rig_c>")
    endif()
endif()
