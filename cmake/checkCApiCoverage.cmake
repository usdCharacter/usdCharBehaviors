# Fails when a function capi/brain_c.h, capi/brain_trace_c.h or
# capi/brain_rig_c.h declares with
# BRAIN_C_API is missing from docs/c-api.md, is not covered by an export
# pattern of its library's version script (capi/brain_c.map,
# capi/brain_rig_c.map), or is not called by its C99 driver
# (tests/brainE2ECApi.c, tests/brainE2ETraceCApi.c, tests/brainE2ERigCApi.c);
# and when docs/c-api.md
# calls a brain_* function neither header declares.
#   cmake [-DBRAIN_SOURCE_DIR=<repository root>] -P cmake/checkCApiCoverage.cmake
# Without BRAIN_SOURCE_DIR the repository is the parent of this script's
# directory. ctest runs it as docsCApiCurrent and bin/lint as c-api.
cmake_minimum_required(VERSION 3.26)

if (NOT DEFINED BRAIN_SOURCE_DIR)
    get_filename_component(BRAIN_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/brainCApiFunctions.cmake")

# Each header with its export list and its C99 driver: brain_c.h and
# brain_trace_c.h (in every library, exported by brain_c.map), and the rig
# bridge brain_rig_c.h (in the brain_rig_c library, which exports all three
# through brain_rig_c.map).
set(_doc "${BRAIN_SOURCE_DIR}/docs/c-api.md")
if (NOT EXISTS "${_doc}")
    message(FATAL_ERROR "checkCApiCoverage: ${_doc} does not exist")
endif()
file(READ "${_doc}" _doc_text)
set(_apis "brain_c|brain_c|brainE2ECApi.c" "brain_trace_c|brain_c|brainE2ETraceCApi.c"
          "brain_rig_c|brain_rig_c|brainE2ERigCApi.c")

set(_all_functions)
set(_undocumented)
set(_unexported)
set(_undriven)
foreach(_api IN LISTS _apis)
    string(REPLACE "|" ";" _parts "${_api}")
    list(GET _parts 0 _header_name)
    list(GET _parts 1 _map_name)
    list(GET _parts 2 _driver_name)
    set(_header "${BRAIN_SOURCE_DIR}/capi/${_header_name}.h")
    set(_map "${BRAIN_SOURCE_DIR}/capi/${_map_name}.map")
    set(_driver "${BRAIN_SOURCE_DIR}/tests/${_driver_name}")
    foreach(_file IN ITEMS "${_header}" "${_map}" "${_driver}")
        if (NOT EXISTS "${_file}")
            message(FATAL_ERROR "checkCApiCoverage: ${_file} does not exist")
        endif()
    endforeach()

    brain_c_api_functions("${_header}" _functions)
    list(APPEND _all_functions ${_functions})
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

    foreach(_function IN LISTS _functions)
        # The whole name, not a "_suffix" shorthand of it.
        if (NOT _doc_text MATCHES "(^|[^A-Za-z0-9_])${_function}([^A-Za-z0-9_]|$)")
            list(APPEND _undocumented "${_function} (capi/${_header_name}.h)")
        endif()
        set(_exported FALSE)
        foreach(_pattern IN LISTS _export_patterns)
            if (_function MATCHES "${_pattern}")
                set(_exported TRUE)
            endif()
        endforeach()
        if (NOT _exported)
            list(APPEND _unexported "${_function} (capi/${_map_name}.map)")
        endif()
        if (NOT _driver_text MATCHES "(^|[^A-Za-z0-9_])${_function}[ \t\r\n]*\\(")
            list(APPEND _undriven "${_function} (tests/${_driver_name})")
        endif()
    endforeach()
endforeach()

# Calls in the page (prose and examples) of functions that do not exist.
string(REGEX MATCHALL "brain_[a-z0-9_]+\\(" _calls "${_doc_text}")
set(_stale)
foreach(_call IN LISTS _calls)
    string(REGEX REPLACE "\\($" "" _name "${_call}")
    if (NOT _name IN_LIST _all_functions AND NOT _name IN_LIST _stale)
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
    "docs/c-api.md does not name function(s) the C API headers declare"
    "describe each in docs/c-api.md and add it to the page's function index")
_report(_unexported
    "a version script exports no pattern that covers function(s) of its header"
    "name the function brain_*, or add a pattern to the global section of the .map named")
_report(_undriven
    "a C99 driver never calls function(s) of its header"
    "call each from the driver named, with at least one check")
_report(_stale
    "docs/c-api.md calls function(s) no C API header declares"
    "correct the name in docs/c-api.md, or declare the function")
if (_failed)
    message(FATAL_ERROR "the C API, its documentation and its tests are out of step")
endif()

list(LENGTH _all_functions _count)
message(STATUS "C API: ${_count} functions of brain_c.h, brain_trace_c.h and brain_rig_c.h, each in "
    "docs/c-api.md, exported by its .map and called by its C99 driver")
