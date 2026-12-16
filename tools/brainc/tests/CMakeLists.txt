# The brainc command line tests (braincTest.cmake holds the cases) and the
# cross-check of the walk against the Python validator.
set(_brainc_work "${CMAKE_CURRENT_BINARY_DIR}/work")
set(_brainc_cases usage hero check strict printDesc manifest errors)
if (TARGET brainRig)
    list(APPEND _brainc_cases rigexec)
endif()
foreach (_case IN LISTS _brainc_cases)
    string(SUBSTRING "${_case}" 0 1 _first)
    string(SUBSTRING "${_case}" 1 -1 _rest)
    string(TOUPPER "${_first}" _first)
    add_test(NAME brainc${_first}${_rest}
        COMMAND "${CMAKE_COMMAND}"
            "-DCASE=${_case}"
            "-DBRAINC=$<TARGET_FILE:brainc>"
            "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DWORK_DIR=${_brainc_work}"
            "-DCASES_DIR=${BRAINLOADER_NEGATIVE_CASES_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/braincTest.cmake")
    set_tests_properties(brainc${_first}${_rest} PROPERTIES LABELS brainc)
endforeach()
if (BRAINLOADER_NEGATIVE_CASES_DIR)
    set_tests_properties(braincErrors PROPERTIES
        FIXTURES_REQUIRED brainLoaderNegativeCases)
endif()

# The Python validator against the C++ walk, where a Python that can
# import pxr is to be had (USDBRAIN_PYTHON_EXECUTABLE picks one): on every
# example and every negative layer, the walk must report each error the
# validator reports.
set(_brainc_python "${USDBRAIN_PYTHON_EXECUTABLE}")
if (NOT _brainc_python)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if (Python3_Interpreter_FOUND)
        set(_brainc_python "${Python3_EXECUTABLE}")
    endif()
endif()
if (_brainc_python)
    execute_process(COMMAND "${_brainc_python}" -c "import pxr.Usd"
        RESULT_VARIABLE _brainc_no_pxr OUTPUT_QUIET ERROR_QUIET)
    if (_brainc_no_pxr)
        set(_brainc_python "")
    endif()
endif()
if (_brainc_python AND BRAINLOADER_NEGATIVE_CASES_DIR)
    set(_brainc_ball "")
    if (TARGET brainRig)
        set(_brainc_ball --ball-rigexec
            "${PROJECT_SOURCE_DIR}/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec")
    endif()
    add_test(NAME braincValidatorCrossCheck
        COMMAND "${_brainc_python}"
            "${CMAKE_CURRENT_SOURCE_DIR}/crossCheckValidator.py"
            --brainc "$<TARGET_FILE:brainc>"
            --validator "${PROJECT_SOURCE_DIR}/libs/usdBrain/python"
            --plugin "${BRAINLOADER_SCHEMA_PLUGIN_DIR}"
            --cases "${BRAINLOADER_NEGATIVE_CASES_DIR}"
            --examples "${PROJECT_SOURCE_DIR}/examples"
            ${_brainc_ball})
    set_tests_properties(braincValidatorCrossCheck PROPERTIES
        LABELS brainc FIXTURES_REQUIRED brainLoaderNegativeCases)
else()
    message(STATUS "usdBrain: no Python that can import pxr; the "
                   "braincValidatorCrossCheck test is not registered")
endif()
