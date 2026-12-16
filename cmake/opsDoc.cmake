# Keeps the op table of docs/ops.md equal to what the registry holds.
#
#   cmake -DBRAIN_OPS_DOC_TOOL=<brainOpsDoc> -DBRAIN_OPS_DOC=<docs/ops.md>
#         -DBRAIN_OPS_DOC_MODE=check|update -P cmake/opsDoc.cmake
#
# The table sits in the document between the two marker lines below.
# check  fails when the text between them differs from the tool's output.
# update rewrites it in place.

cmake_minimum_required(VERSION 3.20)

foreach (_var BRAIN_OPS_DOC_TOOL BRAIN_OPS_DOC BRAIN_OPS_DOC_MODE)
    if (NOT DEFINED ${_var})
        message(FATAL_ERROR "pass -D${_var}=...")
    endif()
endforeach()

set(_begin "<!-- BEGIN GENERATED OP TABLE: brainOpsDoc writes this, do not edit -->")
set(_end "<!-- END GENERATED OP TABLE -->")

execute_process(COMMAND "${BRAIN_OPS_DOC_TOOL}"
    RESULT_VARIABLE _status OUTPUT_VARIABLE _table ERROR_VARIABLE _err)
if (NOT _status EQUAL 0)
    message(FATAL_ERROR "${BRAIN_OPS_DOC_TOOL} failed (${_status}): ${_err}")
endif()
string(REPLACE "\r" "" _table "${_table}")
string(STRIP "${_table}" _table)

file(READ "${BRAIN_OPS_DOC}" _doc)
string(REPLACE "\r" "" _doc "${_doc}")
string(FIND "${_doc}" "${_begin}" _b)
string(FIND "${_doc}" "${_end}" _e)
if (_b EQUAL -1 OR _e EQUAL -1 OR _e LESS _b)
    message(FATAL_ERROR
        "${BRAIN_OPS_DOC} lacks the generated-table markers:\n  ${_begin}\n  ${_end}")
endif()
string(LENGTH "${_begin}" _beginLength)
math(EXPR _from "${_b} + ${_beginLength}")
math(EXPR _length "${_e} - ${_from}")
string(SUBSTRING "${_doc}" 0 ${_from} _head)
string(SUBSTRING "${_doc}" ${_from} ${_length} _current)
string(SUBSTRING "${_doc}" ${_e} -1 _tail)
string(STRIP "${_current}" _current)

if (BRAIN_OPS_DOC_MODE STREQUAL "update")
    if (_current STREQUAL _table)
        message(STATUS "${BRAIN_OPS_DOC} is current")
    else()
        file(WRITE "${BRAIN_OPS_DOC}" "${_head}\n\n${_table}\n\n${_tail}")
        message(STATUS "rewrote the op table of ${BRAIN_OPS_DOC}")
    endif()
elseif (BRAIN_OPS_DOC_MODE STREQUAL "check")
    if (NOT _current STREQUAL _table)
        message(FATAL_ERROR
            "The op table of ${BRAIN_OPS_DOC} is stale: it differs from what "
            "the op registry holds.\nRegenerate it and commit the result:\n"
            "  cmake --build <build dir> --target updateOpsDoc")
    endif()
    message(STATUS "the op table of ${BRAIN_OPS_DOC} matches the registry")
else()
    message(FATAL_ERROR "BRAIN_OPS_DOC_MODE must be check or update")
endif()
