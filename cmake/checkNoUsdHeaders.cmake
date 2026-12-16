# The USD boundary check: no file of the USD-free band may include an
# OpenUSD header or name one of its core types.
#
#   cmake -P cmake/checkNoUsdHeaders.cmake
#   cmake -DBRAIN_SCAN_ROOT=<dir> -DBRAIN_SCAN_DIRS=<a,b,c> -P cmake/checkNoUsdHeaders.cmake
#
# Without arguments it scans the band of this checkout. BRAIN_SCAN_ROOT is
# the directory the reported paths are relative to (default: the parent of
# this file's directory); BRAIN_SCAN_DIRS is a comma-separated list of
# directories under it, scanned recursively (default: the band below). A
# directory that does not exist is skipped, so a library joins the check
# the moment it has sources. BRAIN_SCAN_EXCLUDE is a comma-separated list
# of directories under the root that are left out though a scanned
# directory holds them (default: tools/brainc and tools/brainbake, the
# USD-bound compiler and bake front ends, which live beside the USD-free
# tools; libs/brainLoader and libs/brainScene are USD-bound and not in the
# band at all).
#
# A violation is, outside comments:
#   - an #include of pxr/ in either form: <pxr/...> or "pxr/..."
#   - one of the identifiers SdfPath, TfToken, VtValue, UsdStage, UsdPrim
#     as a whole word (so "USD-free" and "OpenUSD" in prose never match,
#     and neither does a longer name such as MyUsdPrimLike)
# Each is reported as file:line and the script ends with a fatal error.
#
# Comment stripping knows // and /* */ and does not start a comment inside
# a string or character literal. It does not know raw string literals: a
# R"(...)" holding // or /* is read as holding a comment. Identifiers inside
# ordinary string literals count as violations; that is deliberate, since an
# error message that names an OpenUSD type belongs on the USD-bound side.
#
# Exit status: 0 clean, non-zero with the list on a violation.

cmake_minimum_required(VERSION 3.20)

if (NOT DEFINED BRAIN_SCAN_ROOT)
    get_filename_component(BRAIN_SCAN_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
if (NOT DEFINED BRAIN_SCAN_DIRS)
    # The USD-free band. Keep in step with docs/architecture.md.
    set(BRAIN_SCAN_DIRS
        "libs/brainBinary,libs/brainOps,libs/brainCompile,libs/brainRuntime,libs/brainRig,libs/brainRigOps,libs/brainRobot,libs/brainTrace,capi,tests,tools,cmake/consumerTest")
    if (NOT DEFINED BRAIN_SCAN_EXCLUDE)
        set(BRAIN_SCAN_EXCLUDE "tools/brainc,tools/brainbake")
    endif()
endif()
if (NOT DEFINED BRAIN_SCAN_EXCLUDE)
    set(BRAIN_SCAN_EXCLUDE "")
endif()
string(REPLACE "," ";" _dirs "${BRAIN_SCAN_DIRS}")
string(REPLACE "," ";" _excluded "${BRAIN_SCAN_EXCLUDE}")

set(_extensions h hh hpp hxx inl c cc cpp cxx)
set(_identifiers "SdfPath|TfToken|VtValue|UsdStage|UsdPrim")

# Characters a CMake list cannot carry are swapped for control characters
# while a file is split into lines: a backslash would escape the separator
# and an unbalanced bracket would swallow it.
string(ASCII 28 _BSL)
string(ASCII 29 _LBR)
string(ASCII 30 _RBR)
string(ASCII 31 _SEM)

# Strips the comments of the line in _line. _inBlock carries a /* */ comment
# across lines. Sets _code to what is left. (A macro without parameters: a
# macro parameter would be re-evaluated as CMake code.)
macro(_brain_strip_line)
    set(_rest "${_line}")
    set(_code "")
    while (NOT _rest STREQUAL "")
        if (_inBlock)
            string(FIND "${_rest}" "*/" _end)
            if (_end EQUAL -1)
                set(_rest "")
            else()
                math(EXPR _end "${_end} + 2")
                string(SUBSTRING "${_rest}" ${_end} -1 _rest)
                string(APPEND _code " ")
                set(_inBlock FALSE)
            endif()
            continue()
        endif()
        # The first of: a comment opener, a string, a character literal.
        string(REGEX MATCH "//|/\\*|\"|'" _token "${_rest}")
        if (_token STREQUAL "")
            string(APPEND _code "${_rest}")
            set(_rest "")
            break()
        endif()
        string(FIND "${_rest}" "${_token}" _at)
        string(SUBSTRING "${_rest}" 0 ${_at} _head)
        string(APPEND _code "${_head}")
        math(EXPR _after "${_at} + 1")
        if (_token STREQUAL "//")
            set(_rest "")
        elseif (_token STREQUAL "/*")
            math(EXPR _after "${_at} + 2")
            string(SUBSTRING "${_rest}" ${_after} -1 _rest)
            set(_inBlock TRUE)
        else()
            # A literal: copy it through its closing quote, stepping over
            # escaped characters. An unterminated one runs to the line end.
            string(SUBSTRING "${_rest}" ${_after} -1 _tail)
            string(REGEX MATCH "^([^${_BSL}${_token}]|${_BSL}.)*${_token}" _literal "${_tail}")
            if (_literal STREQUAL "" AND _token STREQUAL "'")
                # A lone apostrophe (a digit separator): plain text.
                string(APPEND _code "'")
                set(_rest "${_tail}")
            elseif (_literal STREQUAL "")
                string(APPEND _code "${_token}${_tail}")
                set(_rest "")
            else()
                string(APPEND _code "${_token}${_literal}")
                string(LENGTH "${_literal}" _len)
                string(SUBSTRING "${_tail}" ${_len} -1 _rest)
            endif()
        endif()
    endwhile()
endmacro()

set(_violations "")
set(_fileCount 0)
foreach (_dir IN LISTS _dirs)
    if (NOT IS_DIRECTORY "${BRAIN_SCAN_ROOT}/${_dir}")
        continue()
    endif()
    set(_globs "")
    foreach (_ext IN LISTS _extensions)
        list(APPEND _globs "${BRAIN_SCAN_ROOT}/${_dir}/*.${_ext}")
    endforeach()
    file(GLOB_RECURSE _files LIST_DIRECTORIES false ${_globs})
    list(SORT _files)
    foreach (_file IN LISTS _files)
        set(_skip FALSE)
        foreach (_exclude IN LISTS _excluded)
            string(FIND "${_file}" "${BRAIN_SCAN_ROOT}/${_exclude}/" _at)
            if (_at EQUAL 0)
                set(_skip TRUE)
            endif()
        endforeach()
        if (_skip)
            continue()
        endif()
        math(EXPR _fileCount "${_fileCount} + 1")
        file(READ "${_file}" _text)
        # Nothing to find in a file that never spells any of the words;
        # most files leave here.
        if (NOT _text MATCHES "pxr|${_identifiers}")
            continue()
        endif()
        file(RELATIVE_PATH _name "${BRAIN_SCAN_ROOT}" "${_file}")
        string(REPLACE "\r" "" _text "${_text}")
        string(REPLACE "\\" "${_BSL}" _text "${_text}")
        string(REPLACE "[" "${_LBR}" _text "${_text}")
        string(REPLACE "]" "${_RBR}" _text "${_text}")
        string(REPLACE ";" "${_SEM}" _text "${_text}")
        string(REPLACE "\n" ";" _lines "${_text}")
        set(_inBlock FALSE)
        set(_number 0)
        foreach (_line IN LISTS _lines)
            math(EXPR _number "${_number} + 1")
            if (NOT _inBlock AND NOT _line MATCHES "pxr|${_identifiers}")
                # Still track a block comment that opens on this line.
                if (NOT _line MATCHES "/\\*")
                    continue()
                endif()
            endif()
            _brain_strip_line()
            if (_code MATCHES "#[ \t]*include[ \t]*[<\"][ \t]*pxr[/${_BSL}]")
                list(APPEND _violations
                    "${_name}:${_number}: includes an OpenUSD header (pxr/)")
            endif()
            if (_code MATCHES "(^|[^A-Za-z0-9_])(${_identifiers})([^A-Za-z0-9_]|$)")
                list(APPEND _violations
                    "${_name}:${_number}: names the OpenUSD type ${CMAKE_MATCH_2}")
            endif()
        endforeach()
    endforeach()
endforeach()

if (_violations)
    list(LENGTH _violations _count)
    list(JOIN _violations "\n  " _report)
    message(FATAL_ERROR
        "USD boundary: ${_count} violation(s) in the USD-free band\n  ${_report}\n"
        "The USD-free band (brainBinary, brainOps, brainCompile, brainRuntime, "
        "brainRig, brainRigOps, brainRobot, brainTrace, brain_c) includes no OpenUSD header and names no OpenUSD "
        "type. Move the code to the USD-bound side (libs/usdBrain, "
        "libs/brainLoader) and hand the band plain ids, values and labels.")
endif()
message(STATUS "USD boundary: ${_fileCount} files of the USD-free band are clean")
