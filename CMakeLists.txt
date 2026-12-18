cmake_minimum_required(VERSION 3.26)
project(usdBrain VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USDBRAIN_BUILD_TESTS "Build the usdBrain tests" ON)
option(USDBRAIN_WITH_RIGEXEC
       "Build brainRig, the adapter over the USD-free rigExecRuntime" ON)
option(USDBRAIN_INSTALL "Install the libraries, headers and CMake package" ON)
option(USDBRAIN_BUILD_SCHEMAS
       "Install and test the codeless USD schema plugin (libs/usdBrain)" ON)
option(USDBRAIN_WITH_USD
       "Build the USD-bound scene walk and brainc (needs OpenUSD)" OFF)
option(USDBRAIN_WITH_RIGEXEC_USD
       "Build the live-evaluator DCC binding; needs a USD-enabled rigExec SDK" OFF)
set(USDBRAIN_SANITIZE "" CACHE STRING
    "Sanitizers to build everything with, e.g. address,undefined (GCC and Clang)")

if (USDBRAIN_SANITIZE)
    if (MSVC)
        message(FATAL_ERROR "USDBRAIN_SANITIZE is for GCC and Clang")
    endif()
    add_compile_options(-fsanitize=${USDBRAIN_SANITIZE} -fno-omit-frame-pointer
                        -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${USDBRAIN_SANITIZE})
endif()

# --- Version constants -------------------------------------------------------
# The two versions that cross this repository's boundary are defined once,
# in the headers, and read from there so the CMake package can report them.
function(brain_read_constant out file regex what)
    if (NOT EXISTS "${file}")
        message(FATAL_ERROR "Cannot read ${what}: ${file} does not exist")
    endif()
    file(STRINGS "${file}" _line REGEX "${regex}" LIMIT_COUNT 1)
    if (NOT _line MATCHES "${regex}")
        message(FATAL_ERROR
            "Cannot read ${what} from ${file}: no line matches \"${regex}\". "
            "If the definition was reworded, update the pattern in the root "
            "CMakeLists.txt.")
    endif()
    set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

brain_read_constant(USDBRAIN_FORMAT_VERSION
    "${PROJECT_SOURCE_DIR}/libs/brainBinary/program.h"
    "kBrainFormatVersion[ \t]*=[ \t]*([0-9]+)"
    "the .brainexec format version (kBrainFormatVersion)")
brain_read_constant(USDBRAIN_C_API_VERSION
    "${PROJECT_SOURCE_DIR}/capi/brain_c.h"
    "^[ \t]*#[ \t]*define[ \t]+BRAIN_C_API_VERSION[ \t]+([0-9]+)"
    "the C API version (BRAIN_C_API_VERSION)")
brain_read_constant(USDBRAIN_RIG_C_API_VERSION
    "${PROJECT_SOURCE_DIR}/capi/brain_rig_c.h"
    "^[ \t]*#[ \t]*define[ \t]+BRAIN_RIG_C_API_VERSION[ \t]+([0-9]+)"
    "the rig bridge's C API version (BRAIN_RIG_C_API_VERSION)")
message(STATUS "usdBrain ${PROJECT_VERSION}: .brainexec format "
               "${USDBRAIN_FORMAT_VERSION}, C API ${USDBRAIN_C_API_VERSION}")

# brainOps locks its registry; its users inherit the thread library.
find_package(Threads REQUIRED)

# The USD-free band. None of these may include an OpenUSD header;
# cmake/checkNoUsdHeaders.cmake fails the build on one.
include(cmake/brainFlags.cmake)

if (USDBRAIN_BUILD_TESTS)
    enable_testing()
endif()

# A directory joins the build once it has a CMakeLists.txt.
function(brain_add_subdirectory dir)
    if (EXISTS "${PROJECT_SOURCE_DIR}/${dir}/CMakeLists.txt")
        add_subdirectory(${dir})
    endif()
endfunction()

brain_add_subdirectory(libs/brainBinary)
brain_add_subdirectory(libs/brainOps)
brain_add_subdirectory(libs/brainCompile)
brain_add_subdirectory(libs/brainRuntime)
brain_add_subdirectory(libs/brainRobot)
# Debugger recordings (.braintrace) and their command line.
brain_add_subdirectory(libs/brainTrace)
brain_add_subdirectory(tools/braintrace)

# The rigExec this build is against, for the package config and the docs.
set(USDBRAIN_RIGEXEC_VERSION "")
set(USDBRAIN_RIGEXEC_FORMAT_VERSION "")
set(USDBRAIN_RIGEXEC_REGISTRY_ABI_VERSION "")
if (USDBRAIN_WITH_RIGEXEC)
    find_package(rigExec CONFIG REQUIRED)
    set(USDBRAIN_RIGEXEC_VERSION "${rigExec_VERSION}")
    # .rigexec format and op registry ABI, from the installed headers the
    # rigExec::rigExecRuntime target points at. brainRig compiles against
    # the same headers, so these are the values a RigPin is stamped with.
    get_target_property(_brain_rigexec_includes
        rigExec::rigExecRuntime INTERFACE_INCLUDE_DIRECTORIES)
    if (NOT _brain_rigexec_includes)
        message(FATAL_ERROR
            "rigExec::rigExecRuntime has no include directories; cannot read "
            "the .rigexec format and registry ABI versions")
    endif()
    # Looked up afresh on every configure: the prefix may have changed.
    unset(USDBRAIN_RIGEXEC_FORMAT_HEADER CACHE)
    unset(USDBRAIN_RIGEXEC_REGISTRY_HEADER CACHE)
    find_file(USDBRAIN_RIGEXEC_FORMAT_HEADER rigExecBinary/format.h
        PATHS ${_brain_rigexec_includes} NO_DEFAULT_PATH)
    find_file(USDBRAIN_RIGEXEC_REGISTRY_HEADER rigExec/api/registry.h
        PATHS ${_brain_rigexec_includes} NO_DEFAULT_PATH)
    mark_as_advanced(USDBRAIN_RIGEXEC_FORMAT_HEADER USDBRAIN_RIGEXEC_REGISTRY_HEADER)
    if (NOT USDBRAIN_RIGEXEC_FORMAT_HEADER OR NOT USDBRAIN_RIGEXEC_REGISTRY_HEADER)
        message(FATAL_ERROR
            "rigExecBinary/format.h or rigExec/api/registry.h was not found "
            "under the include directories of rigExec::rigExecRuntime "
            "(${_brain_rigexec_includes})")
    endif()
    brain_read_constant(USDBRAIN_RIGEXEC_FORMAT_VERSION
        "${USDBRAIN_RIGEXEC_FORMAT_HEADER}"
        "[^A-Za-z0-9_]RigExecFormatVersion[ \t]*=[ \t]*([0-9]+)"
        "the .rigexec format version (RigExecFormatVersion)")
    brain_read_constant(USDBRAIN_RIGEXEC_REGISTRY_ABI_VERSION
        "${USDBRAIN_RIGEXEC_REGISTRY_HEADER}"
        "kRigExecRegistryAbiVersion[ \t]*=[ \t]*([0-9]+)"
        "the rigExec op registry ABI version (kRigExecRegistryAbiVersion)")
    message(STATUS "usdBrain: against rigExec ${USDBRAIN_RIGEXEC_VERSION} "
                   "(.rigexec format ${USDBRAIN_RIGEXEC_FORMAT_VERSION}, op registry "
                   "ABI ${USDBRAIN_RIGEXEC_REGISTRY_ABI_VERSION})")
    brain_add_subdirectory(libs/brainRig)
    brain_add_subdirectory(libs/brainRigOps)
endif()

# The C API, after brainRig: with rigExec it also builds brain_rig_c.
brain_add_subdirectory(capi)

# The schema plugin compiles nothing and needs no OpenUSD to build or
# install; its tests register when a Python with pxr is found.
if (USDBRAIN_BUILD_SCHEMAS)
    brain_add_subdirectory(libs/usdBrain)
endif()

# The USD-bound side: the scene walk and the compiler tool over it. These
# are the only directories that may include an OpenUSD header.
if (USDBRAIN_WITH_USD)
    find_package(pxr CONFIG REQUIRED)
    brain_add_subdirectory(libs/brainLoader)
    brain_add_subdirectory(tools/brainc)
    # Phase 2: the engine-asset translators, USD-bound per the design.
    brain_add_subdirectory(translators)
endif()

# The DCC binding over the live, USD-bound rigExec evaluator, and brainbake.
# Needs the scene walk and brainRig, and a rigExec package built WITH
# OpenUSD (one that has rigExec::rigExecScene).
if (USDBRAIN_WITH_RIGEXEC_USD)
    if (NOT USDBRAIN_WITH_USD OR NOT USDBRAIN_WITH_RIGEXEC)
        message(FATAL_ERROR
            "USDBRAIN_WITH_RIGEXEC_USD needs USDBRAIN_WITH_USD=ON and "
            "USDBRAIN_WITH_RIGEXEC=ON")
    endif()
    if (NOT TARGET rigExec::rigExecScene OR NOT TARGET rigExec::rigExecBake)
        message(FATAL_ERROR
            "USDBRAIN_WITH_RIGEXEC_USD needs a rigExec package built with "
            "OpenUSD (RIGEXEC_WITH_USD=ON): the one found at '${rigExec_DIR}' "
            "has no rigExec::rigExecScene or rigExec::rigExecBake target")
    endif()
    brain_add_subdirectory(libs/brainScene)
    brain_add_subdirectory(tools/brainbake)
    # Brains under Hydra, upstream of rigExec's imaging chain; skipped when
    # the OpenUSD package has no imaging.
    brain_add_subdirectory(libs/brainImaging)
endif()

if (USDBRAIN_BUILD_TESTS)
    brain_add_subdirectory(tests)
endif()

# The libraries of the band that exist in this build, in dependency order.
set(USDBRAIN_BAND_TARGETS "")
foreach (_target brainBinary brainOps brainCompile brainRuntime brainRobot brainTrace
                 brainRig brainRigOps brain_c brain_c_static brain_rig_c
                 brain_rig_c_static)
    if (TARGET ${_target})
        list(APPEND USDBRAIN_BAND_TARGETS ${_target})
    endif()
endforeach()

# --- The USD boundary --------------------------------------------------------
# Source half: no file of the band includes pxr/ or names an OpenUSD type.
# Part of ALL, and every band library depends on it, so building any of them
# runs the scan first. It takes a few hundredths of a second.
add_custom_target(boundaryNoUsdHeadersCheck ALL
    COMMAND "${CMAKE_COMMAND}" -P "${PROJECT_SOURCE_DIR}/cmake/checkNoUsdHeaders.cmake"
    COMMENT "USD boundary: scanning the USD-free band"
    VERBATIM)
foreach (_target IN LISTS USDBRAIN_BAND_TARGETS)
    add_dependencies(${_target} boundaryNoUsdHeadersCheck)
endforeach()

if (USDBRAIN_BUILD_TESTS)
    add_test(NAME boundaryNoUsdHeaders
        COMMAND "${CMAKE_COMMAND}" -P "${PROJECT_SOURCE_DIR}/cmake/checkNoUsdHeaders.cmake")
    add_test(NAME boundaryCheckSelfTest
        COMMAND "${CMAKE_COMMAND}" "-DBRAIN_WORK_DIR=${PROJECT_BINARY_DIR}"
                -P "${PROJECT_SOURCE_DIR}/cmake/checkNoUsdHeadersSelfTest.cmake")

    # Link half: the built brain_c shared library depends on no OpenUSD or
    # TBB library. Skipped, not failed, without the target or the tools.
    if (TARGET brain_c)
        add_test(NAME boundaryNoUsdLinkage
            COMMAND "${CMAKE_COMMAND}" "-DBRAIN_LIBRARY=$<TARGET_FILE:brain_c>"
                    -P "${PROJECT_SOURCE_DIR}/cmake/checkNoUsdLinkage.cmake")
    else()
        add_test(NAME boundaryNoUsdLinkage
            COMMAND "${CMAKE_COMMAND}" -DBRAIN_LIBRARY=
                    -P "${PROJECT_SOURCE_DIR}/cmake/checkNoUsdLinkage.cmake")
    endif()
    set_tests_properties(boundaryNoUsdLinkage PROPERTIES
        SKIP_REGULAR_EXPRESSION "boundaryNoUsdLinkage SKIPPED")
endif()

# --- The op table of docs/ops.md ---------------------------------------------
if (TARGET brainOps)
    add_executable(brainOpsDoc tools/brainOpsDoc.cpp)
    brain_apply_flags(brainOpsDoc)
    target_link_libraries(brainOpsDoc PRIVATE brainOps)
    add_dependencies(brainOpsDoc boundaryNoUsdHeadersCheck)

    # Rewrites the generated table in the source tree. Run after adding,
    # removing or changing a built-in op, and commit the result.
    add_custom_target(updateOpsDoc
        COMMAND "${CMAKE_COMMAND}"
                "-DBRAIN_OPS_DOC_TOOL=$<TARGET_FILE:brainOpsDoc>"
                "-DBRAIN_OPS_DOC=${PROJECT_SOURCE_DIR}/docs/ops.md"
                -DBRAIN_OPS_DOC_MODE=update
                -P "${PROJECT_SOURCE_DIR}/cmake/opsDoc.cmake"
        DEPENDS brainOpsDoc
        COMMENT "Regenerating the op table of docs/ops.md"
        VERBATIM)

    if (USDBRAIN_BUILD_TESTS)
        add_test(NAME docsOpsTableCurrent
            COMMAND "${CMAKE_COMMAND}"
                    "-DBRAIN_OPS_DOC_TOOL=$<TARGET_FILE:brainOpsDoc>"
                    "-DBRAIN_OPS_DOC=${PROJECT_SOURCE_DIR}/docs/ops.md"
                    -DBRAIN_OPS_DOC_MODE=check
                    -P "${PROJECT_SOURCE_DIR}/cmake/opsDoc.cmake")
    endif()
endif()

# --- The C API against its documentation, export list and C99 driver ----------
if (USDBRAIN_BUILD_TESTS AND TARGET brain_c)
    add_test(NAME docsCApiCurrent
        COMMAND "${CMAKE_COMMAND}" "-DBRAIN_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
                -P "${PROJECT_SOURCE_DIR}/cmake/checkCApiCoverage.cmake")
endif()

# --- Install and the usdBrain CMake package ----------------------------------
# find_package(usdBrain CONFIG) gives usdBrain::brain_c (the shared C API),
# usdBrain::brain_c_static, and the static C++ libraries usdBrain::brainBinary,
# brainOps, brainCompile, brainRuntime and, in a build with rigExec, brainRig.
if (USDBRAIN_INSTALL AND USDBRAIN_BAND_TARGETS)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)
    set(USDBRAIN_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/usdBrain")

    install(TARGETS ${USDBRAIN_BAND_TARGETS}
        EXPORT usdBrainTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

    # Public headers, keeping the <library>/<header> spelling the sources
    # include them by. binaryInternal.h and impl.h are private and stay out.
    function(brain_install_headers target)
        if (NOT TARGET ${target})
            return()
        endif()
        foreach (_header IN LISTS ARGN)
            if (NOT EXISTS "${PROJECT_SOURCE_DIR}/libs/${target}/${_header}")
                message(FATAL_ERROR
                    "Public header libs/${target}/${_header} is listed for "
                    "install in the root CMakeLists.txt but does not exist")
            endif()
            install(FILES "${PROJECT_SOURCE_DIR}/libs/${target}/${_header}"
                DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${target}")
        endforeach()
    endfunction()
    brain_install_headers(brainBinary value.h program.h binary.h hostKinds.h)
    brain_install_headers(brainOps ops.h)
    brain_install_headers(brainCompile desc.h compile.h hostKinds.h)
    brain_install_headers(brainRuntime runtime.h)
    brain_install_headers(brainRobot jointLoop.h)
    brain_install_headers(brainTrace format.h recorder.h reader.h script.h)
    brain_install_headers(brainRig rigBinding.h jointAngles.h)
    brain_install_headers(brainRigOps kernels.h ops.h)
    if (TARGET brain_c OR TARGET brain_c_static)
        install(FILES "${PROJECT_SOURCE_DIR}/capi/brain_c.h"
                      "${PROJECT_SOURCE_DIR}/capi/brain_trace_c.h"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    endif()
    if (TARGET brain_rig_c)
        install(FILES "${PROJECT_SOURCE_DIR}/capi/brain_rig_c.h"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
        # brain_rig_c loads rigExec's two shared libraries from its own
        # directory: the prefix carries them, so a plugin copies one folder.
        install(FILES $<TARGET_FILE:rigExec::rigExecBuiltins>
                      $<TARGET_FILE:rigExec::rigExecOpCore>
            DESTINATION "$<IF:$<PLATFORM_ID:Windows>,${CMAKE_INSTALL_BINDIR},${CMAKE_INSTALL_LIBDIR}>")
    endif()

    install(EXPORT usdBrainTargets
        NAMESPACE usdBrain::
        DESTINATION "${USDBRAIN_INSTALL_CMAKEDIR}")

    set(USDBRAIN_CONFIG_WITH_RIGEXEC OFF)
    set(USDBRAIN_CONFIG_RIG_C_API_VERSION "")
    if (TARGET brainRig)
        set(USDBRAIN_CONFIG_WITH_RIGEXEC ON)
    endif()
    if (TARGET brain_rig_c)
        set(USDBRAIN_CONFIG_RIG_C_API_VERSION "${USDBRAIN_RIG_C_API_VERSION}")
    endif()
    configure_package_config_file(
        "${PROJECT_SOURCE_DIR}/cmake/usdBrainConfig.cmake.in"
        "${PROJECT_BINARY_DIR}/usdBrainConfig.cmake"
        INSTALL_DESTINATION "${USDBRAIN_INSTALL_CMAKEDIR}"
        NO_SET_AND_CHECK_MACRO)
    # Prototype: a minor version may break source or binary compatibility.
    write_basic_package_version_file(
        "${PROJECT_BINARY_DIR}/usdBrainConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY SameMinorVersion)
    install(FILES
        "${PROJECT_BINARY_DIR}/usdBrainConfig.cmake"
        "${PROJECT_BINARY_DIR}/usdBrainConfigVersion.cmake"
        DESTINATION "${USDBRAIN_INSTALL_CMAKEDIR}")
endif()
