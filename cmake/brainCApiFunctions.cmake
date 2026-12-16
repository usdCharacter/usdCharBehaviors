# The functions capi/brain_c.h declares: every name declared with
# BRAIN_C_API. One extraction, shared by the symbol test
# (capi/tests/checkSymbols.cmake) and the C API coverage check
# (cmake/checkCApiCoverage.cmake), so the two cannot disagree about what
# the API is.
#   brain_c_api_functions(<header> <out-var>)
function(brain_c_api_functions header out)
    if (NOT EXISTS "${header}")
        message(FATAL_ERROR "brain_c_api_functions: ${header} does not exist")
    endif()
    file(READ "${header}" _text)
    # "BRAIN_C_API <return type> <name>(", the type possibly on several
    # lines. The macro's own definitions have no brain_ name before their
    # parenthesis and do not match.
    string(REGEX MATCHALL
        "BRAIN_C_API[^;(){}#]*[ \t\r\n*](brain_[a-z0-9_]+)[ \t\r\n]*\\("
        _declarations "${_text}")
    set(_functions)
    foreach(_declaration IN LISTS _declarations)
        string(REGEX REPLACE "[ \t\r\n]*\\($" "" _name "${_declaration}")
        string(REGEX REPLACE "^.*[ \t\r\n*]" "" _name "${_name}")
        list(APPEND _functions "${_name}")
    endforeach()
    list(LENGTH _functions _count)
    if (_count EQUAL 0)
        message(FATAL_ERROR
            "found no BRAIN_C_API function declarations in ${header}. If the "
            "declarations were reworded, update the pattern in "
            "cmake/brainCApiFunctions.cmake.")
    endif()
    # Every use of the macro outside the preprocessor lines is a
    # declaration this found.
    string(REGEX REPLACE "#[ \t]*define[ \t]+BRAIN_C_API[^\n]*" "" _rest "${_text}")
    # The bare macro only: BRAIN_C_API_VERSION in a comment is no use.
    string(REGEX MATCHALL "BRAIN_C_API([^A-Za-z0-9_]|$)" _uses "${_rest}")
    list(LENGTH _uses _use_count)
    # "defined(BRAIN_C_BUILD)" and the like do not contain the bare macro.
    if (NOT _use_count EQUAL _count)
        message(FATAL_ERROR
            "${header} uses BRAIN_C_API ${_use_count} time(s) but "
            "${_count} function declaration(s) were recognised. Declare each "
            "function as 'BRAIN_C_API <type> brain_<name>(...)', or update "
            "the pattern in cmake/brainCApiFunctions.cmake.")
    endif()
    list(REMOVE_DUPLICATES _functions)
    list(LENGTH _functions _unique)
    if (NOT _unique EQUAL _count)
        message(FATAL_ERROR "${header} declares a function twice")
    endif()
    set(${out} "${_functions}" PARENT_SCOPE)
endfunction()
