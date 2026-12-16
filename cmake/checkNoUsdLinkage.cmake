# The link-time half of the USD boundary: the built brain_c shared library
# may not depend on OpenUSD or on TBB, directly or through another library.
#
#   cmake -DBRAIN_LIBRARY=<path to libbrain_c.so> -P cmake/checkNoUsdLinkage.cmake
#
# Checks, each with the tool it needs:
#   ldd      no resolved dependency named libusd_*, libpxr* or libtbb*
#   readelf  no DT_NEEDED entry with such a name (also covers a dependency
#            ldd could not resolve)
#   nm -D    no undefined symbol from the pxr namespace
# A check whose tool is missing is skipped. When the library does not exist,
# the platform is not Linux, or no tool is found, the script prints a line
# starting with "boundaryNoUsdLinkage SKIPPED" and exits 0; ctest turns that
# line into a skipped test (SKIP_REGULAR_EXPRESSION), never a failure.

cmake_minimum_required(VERSION 3.20)

function(brain_skip why)
    message("boundaryNoUsdLinkage SKIPPED: ${why}")
endfunction()

if (NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    brain_skip("the linkage check runs on Linux only (host is ${CMAKE_HOST_SYSTEM_NAME})")
    return()
endif()
if (NOT DEFINED BRAIN_LIBRARY OR BRAIN_LIBRARY STREQUAL "")
    brain_skip("no brain_c library was given (the target is not part of this build)")
    return()
endif()
if (NOT EXISTS "${BRAIN_LIBRARY}")
    brain_skip("${BRAIN_LIBRARY} is not built")
    return()
endif()

find_program(BRAIN_LDD ldd)
find_program(BRAIN_READELF readelf)
find_program(BRAIN_NM nm)
if (NOT BRAIN_LDD AND NOT BRAIN_READELF AND NOT BRAIN_NM)
    brain_skip("none of ldd, readelf and nm is installed")
    return()
endif()

# Library names the band may never load.
set(_forbidden "lib(usd_[A-Za-z0-9_]*|pxr[A-Za-z0-9_]*|tbb[A-Za-z0-9_]*)\\.so[.0-9]*")
set(_problems "")
set(_ran "")

if (BRAIN_LDD)
    execute_process(COMMAND "${BRAIN_LDD}" "${BRAIN_LIBRARY}"
        RESULT_VARIABLE _status OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if (_status EQUAL 0)
        list(APPEND _ran ldd)
        string(REGEX MATCHALL "${_forbidden}" _hits "${_out}")
        list(REMOVE_DUPLICATES _hits)
        foreach (_hit IN LISTS _hits)
            list(APPEND _problems "ldd: depends on ${_hit}")
        endforeach()
    else()
        message(STATUS "ldd could not read the library; skipping that check: ${_err}")
    endif()
endif()

if (BRAIN_READELF)
    execute_process(COMMAND "${BRAIN_READELF}" -d "${BRAIN_LIBRARY}"
        RESULT_VARIABLE _status OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if (_status EQUAL 0)
        list(APPEND _ran readelf)
        string(REGEX MATCHALL "\\(NEEDED\\)[^\n]*" _needed "${_out}")
        foreach (_entry IN LISTS _needed)
            if (_entry MATCHES "${_forbidden}")
                list(APPEND _problems "readelf: DT_NEEDED ${CMAKE_MATCH_0}")
            endif()
        endforeach()
    else()
        message(STATUS "readelf could not read the library; skipping that check: ${_err}")
    endif()
endif()

if (BRAIN_NM)
    execute_process(COMMAND "${BRAIN_NM}" -D --undefined-only "${BRAIN_LIBRARY}"
        RESULT_VARIABLE _status OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if (_status EQUAL 0)
        list(APPEND _ran nm)
        # Mangled names of the pxr namespace: N3pxr... or the versioned
        # inline namespace pxrInternal_v0_25_...
        string(REGEX MATCHALL "[^\n]*(pxrInternal|N3pxr|3pxr[0-9])[^\n]*" _symbols "${_out}")
        list(LENGTH _symbols _count)
        if (_count GREATER 0)
            list(GET _symbols 0 _first)
            string(STRIP "${_first}" _first)
            list(APPEND _problems
                "nm: ${_count} undefined OpenUSD symbol(s), the first is ${_first}")
        endif()
    else()
        message(STATUS "nm could not read the library; skipping that check: ${_err}")
    endif()
endif()

if (NOT _ran)
    brain_skip("no tool could read ${BRAIN_LIBRARY}")
    return()
endif()
list(JOIN _ran ", " _ranText)
if (_problems)
    list(JOIN _problems "\n  " _report)
    message(FATAL_ERROR
        "USD boundary: ${BRAIN_LIBRARY} links OpenUSD or TBB\n  ${_report}\n"
        "brain_c is USD-free: it links brainRuntime, brainBinary and brainOps "
        "only. Remove the dependency from capi/CMakeLists.txt or from the "
        "library that brought it in.")
endif()
message(STATUS "USD boundary: ${BRAIN_LIBRARY} has no OpenUSD or TBB linkage (${_ranText})")
