# Fails when the shared library LIBRARY exports a defined symbol that is
# not a function HEADER declares with BRAIN_C_API, or lacks one of those.
# HEADER may name several headers separated by '|' (brain_rig_c exports
# brain_c.h's functions and brain_rig_c.h's).
#   cmake -DNM=<nm> -DLIBRARY=<libbrain_c.so> -DHEADER=<brain_c.h>[|...]
#         -P checkSymbols.cmake
cmake_minimum_required(VERSION 3.26)

foreach(_required NM LIBRARY HEADER)
    if (NOT DEFINED ${_required})
        message(FATAL_ERROR "checkSymbols.cmake needs -D${_required}=...")
    endif()
endforeach()

if (APPLE)
    set(_nm_arguments -gU)
else()
    set(_nm_arguments -D --defined-only)
endif()
execute_process(
    COMMAND "${NM}" ${_nm_arguments} "${LIBRARY}"
    OUTPUT_VARIABLE _output
    ERROR_VARIABLE _error
    RESULT_VARIABLE _result)
if (NOT _result EQUAL 0)
    message(FATAL_ERROR "nm failed on ${LIBRARY}: ${_error}")
endif()

# Symbols the linker defines in every shared object.
set(_linker_symbols _init _fini __bss_start _edata _end __end__ __bss_end__
    _bss_end__ __bss_start__ __data_start _etext)

string(REPLACE "\n" ";" _lines "${_output}")
set(_exported)
set(_foreign)
foreach(_line IN LISTS _lines)
    string(STRIP "${_line}" _line)
    if (_line STREQUAL "")
        continue()
    endif()
    # "<address> <type> <name>", the name possibly versioned (name@@VER).
    string(REGEX REPLACE "^.*[ \t]" "" _name "${_line}")
    string(REGEX REPLACE "@.*$" "" _name "${_name}")
    if (APPLE)
        string(REGEX REPLACE "^_" "" _name "${_name}")
    endif()
    if (_name IN_LIST _linker_symbols)
        continue()
    endif()
    if (_name MATCHES "^brain_")
        list(APPEND _exported "${_name}")
    else()
        list(APPEND _foreign "${_name}")
    endif()
endforeach()

if (_foreign)
    list(LENGTH _foreign _count)
    list(JOIN _foreign "\n  " _text)
    message(FATAL_ERROR
        "${LIBRARY} exports ${_count} symbol(s) outside the C API:\n  ${_text}")
endif()

# Every function the header declares with BRAIN_C_API is exported.
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/brainCApiFunctions.cmake")
string(REPLACE "|" ";" _headers "${HEADER}")
set(_declared)
foreach(_header IN LISTS _headers)
    brain_c_api_functions("${_header}" _functions)
    list(APPEND _declared ${_functions})
endforeach()
list(LENGTH _declared _declared_count)
set(_missing)
foreach(_function IN LISTS _declared)
    if (NOT _function IN_LIST _exported)
        list(APPEND _missing "${_function}")
    endif()
endforeach()
if (_missing)
    list(JOIN _missing "\n  " _text)
    message(FATAL_ERROR
        "${LIBRARY} does not export function(s) ${HEADER} declares:\n  ${_text}")
endif()

# And nothing is exported under a brain_ name the header does not declare.
set(_undeclared)
foreach(_symbol IN LISTS _exported)
    if (NOT _symbol IN_LIST _declared)
        list(APPEND _undeclared "${_symbol}")
    endif()
endforeach()
if (_undeclared)
    list(JOIN _undeclared "\n  " _text)
    message(FATAL_ERROR
        "${LIBRARY} exports brain_* symbol(s) ${HEADER} does not declare:\n  ${_text}")
endif()

list(LENGTH _exported _count)
message(STATUS "${LIBRARY}: ${_count} exported symbols, all brain_*; "
    "${_declared_count} declared functions present")
