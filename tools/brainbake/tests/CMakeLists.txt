# brainbake on the brainScene fixtures (brainbakeTest.cmake holds the cases).
set(_brainbake_work "${CMAKE_CURRENT_BINARY_DIR}/work")
foreach (_case bake rebuild churn publish)
    string(SUBSTRING "${_case}" 0 1 _first)
    string(SUBSTRING "${_case}" 1 -1 _rest)
    string(TOUPPER "${_first}" _first)
    add_test(NAME brainSceneBake${_first}${_rest}
        COMMAND "${CMAKE_COMMAND}"
            "-DCASE=${_case}"
            "-DBRAINBAKE=$<TARGET_FILE:brainbake>"
            "-DFIXTURES=${PROJECT_SOURCE_DIR}/libs/brainScene/tests/fixtures"
            "-DWORK_DIR=${_brainbake_work}/${_case}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/brainbakeTest.cmake")
    set_tests_properties(brainSceneBake${_first}${_rest} PROPERTIES
        LABELS brainScene)
endforeach()
