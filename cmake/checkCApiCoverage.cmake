# Fails when a function capi/brain_c.h declares with BRAIN_C_API is
# missing from docs/c-api.md, is not covered by an export pattern of
# capi/brain_c.map, or is not called by the C99 driver
# (tests/brainE2ECApi.c); and when docs/c-api.md calls a brain_* function
# the header does not declare.
#   cmake [-DBRAIN_SOURCE_DIR=<repository root>] -P cmake/checkCApiCoverage.cmake
# Without BRAIN_SOURCE_DIR the repository is the parent of this script's
# directory. ctest runs it as docsCApiCurrent and bin/lint as c-api.
cmake_minimum_required(VERSION 3.26)

if (NOT DEFINED BRAIN_SOURCE_DIR)
    get_filename_component(BRAIN_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/brainCApiFunctions.cmake")

set(_header "${BRAIN_SOURCE_DIR}/capi/brain_c.h")
set(_doc "${BRAIN_SOURCE_DIR}/docs/c-api.md")
set(_map "${BRAIN_SOURCE_DIR}/capi/brain_c.map")
set(_driver "${BRAIN_SOURCE_DIR}/tests/brainE2ECApi.c")
foreach(_file IN ITEMS "${_doc}" "${_map}" "${_driver}")
    if (NOT EXISTS "${_file}")
        message(FATAL_ERROR "checkCApiCoverage: ${_file} does not exist")
    endif()
endforeach()

brain_c_api_functions("${_header}" _functions)
file(READ "${_doc}" _doc_text)
file(READ "${_driver}" _driver_text)

# The export patterns of the version script: the globs of its global
# section, as regular expressions.
file(READ "${_map}" _map_text)
string(REGEX REPLACE "/\\*[^*]*\\*+([^/*][^*]*\\*+)*/" "" _map_text "${_map_text}")
if (NOT _map_text MATCHES "global:([^}]*)local:")
    message(FATAL_ERROR "${_map} has no 'global: ... local:' section")
endif()
string(REGEX MATCHALL "[A-Za-z0-9_*?]+" _globs "${CMAKE_MATCH_1}")
set(_export_patterns)
foreach(_glob IN LISTS _globs)
    string(REPLACE "*" ".*" _pattern "${_glob}")
    string(REPLACE "?" "." _pattern "${_pattern}")
    list(APPEND _export_patterns "^${_pattern}$")
endforeach()
if (NOT _export_patterns)
    message(FATAL_ERROR "${_map} exports nothing")
endif()

set(_undocumented)
set(_unexported)
set(_undriven)
foreach(_function IN LISTS _functions)
    # The whole name, not a "_suffix" shorthand of it.
    if (NOT _doc_text MATCHES "(^|[^A-Za-z0-9_])${_function}([^A-Za-z0-9_]|$)")
        list(APPEND _undocumented "${_function}")
    endif()
    set(_exported FALSE)
    foreach(_pattern IN LISTS _export_patterns)
        if (_function MATCHES "${_pattern}")
            set(_exported TRUE)
        endif()
    endforeach()
    if (NOT _exported)
        list(APPEND _unexported "${_function}")
    endif()
    if (NOT _driver_text MATCHES "(^|[^A-Za-z0-9_])${_function}[ \t\r\n]*\\(")
        list(APPEND _undriven "${_function}")
    endif()
endforeach()

# Calls in the page (prose and examples) of functions that do not exist.
string(REGEX MATCHALL "brain_[a-z0-9_]+\\(" _calls "${_doc_text}")
set(_stale)
foreach(_call IN LISTS _calls)
    string(REGEX REPLACE "\\($" "" _name "${_call}")
    if (NOT _name IN_LIST _functions AND NOT _name IN_LIST _stale)
        list(APPEND _stale "${_name}")
    endif()
endforeach()

set(_failed FALSE)
macro(_report list what fix)
    if (${list})
        list(JOIN ${list} "\n  " _text)
        message(SEND_ERROR "${what}:\n  ${_text}\n  fix: ${fix}")
        set(_failed TRUE)
    endif()
endmacro()
_report(_undocumented
    "docs/c-api.md does not name function(s) capi/brain_c.h declares"
    "describe each in docs/c-api.md and add it to the page's function index")
_report(_unexported
    "capi/brain_c.map exports no pattern that covers function(s) of capi/brain_c.h"
    "name the function brain_*, or add a pattern to the global section of capi/brain_c.map")
_report(_undriven
    "tests/brainE2ECApi.c, the C99 driver, never calls function(s) of capi/brain_c.h"
    "call each from tests/brainE2ECApi.c with at least one check")
_report(_stale
    "docs/c-api.md calls function(s) capi/brain_c.h does not declare"
    "correct the name in docs/c-api.md, or declare the function")
if (_failed)
    message(FATAL_ERROR "the C API, its documentation and its tests are out of step")
endif()

list(LENGTH _functions _count)
message(STATUS "C API: ${_count} functions, each in docs/c-api.md, exported by "
    "capi/brain_c.map and called by tests/brainE2ECApi.c")
