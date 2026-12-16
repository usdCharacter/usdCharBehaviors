# Runs the headless Godot smoke test (cmake -P):
#
#   cmake -DGODOT=<godot binary> -DADDON_DIR=<built addons/usdbrain>
#         -DPROJECT_SRC=<plugins/godot/test_project> -DFIXTURE_DIR=<fixtures>
#         -DWORK_DIR=<scratch dir> -P runGodotTest.cmake
#
# Copies the test project, the built addon and the test assets into
# WORK_DIR, imports the project with the editor (which runs the usdBrain
# importers and their rig check), checks that the brain compiled for
# another rig failed to import, then runs run_tests.gd and fails when it
# exits non-zero.

foreach (_var GODOT ADDON_DIR PROJECT_SRC FIXTURE_DIR WORK_DIR)
    if (NOT DEFINED ${_var})
        message(FATAL_ERROR "runGodotTest.cmake needs -D${_var}=...")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
file(COPY "${PROJECT_SRC}/" DESTINATION "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/addons")
file(COPY "${ADDON_DIR}" DESTINATION "${WORK_DIR}/addons")
file(COPY_FILE "${FIXTURE_DIR}/ball.brainexec" "${WORK_DIR}/ball.brainexec")
file(COPY_FILE "${FIXTURE_DIR}/ball.rigexec" "${WORK_DIR}/ball.rigexec")
# The mock brain is pinned to another rig: imported against ball.rigexec it
# must fail; under a name no importer claims it is read as raw bytes.
file(COPY_FILE "${FIXTURE_DIR}/mock.brainexec" "${WORK_DIR}/mismatched.brainexec")
file(COPY_FILE "${FIXTURE_DIR}/mock.brainexec" "${WORK_DIR}/mock_brain.bytes")

execute_process(
    COMMAND "${GODOT}" --headless --path "${WORK_DIR}" --import
    OUTPUT_VARIABLE _import_out ERROR_VARIABLE _import_err
    RESULT_VARIABLE _import_result
    TIMEOUT 300)
file(WRITE "${WORK_DIR}/import.log" "${_import_out}\n${_import_err}")
message(STATUS "import pass exited ${_import_result}; log: ${WORK_DIR}/import.log")
if (NOT EXISTS "${WORK_DIR}/.godot/extension_list.cfg")
    message(FATAL_ERROR "the import pass did not register the extension:\n${_import_out}\n${_import_err}")
endif()
string(FIND "${_import_out}${_import_err}"
       "usdBrain import of res://mismatched.brainexec failed" _refused)
if (_refused EQUAL -1)
    message(FATAL_ERROR "the brain compiled for another rig was not refused at import:\n"
                        "${_import_out}\n${_import_err}")
endif()
string(FIND "${_import_out}${_import_err}"
       "usdBrain import of res://ball.brainexec failed" _wrongly)
if (NOT _wrongly EQUAL -1)
    message(FATAL_ERROR "ball.brainexec failed to import:\n${_import_out}\n${_import_err}")
endif()

execute_process(
    COMMAND "${GODOT}" --headless --path "${WORK_DIR}" --script res://run_tests.gd
    OUTPUT_VARIABLE _run_out ERROR_VARIABLE _run_err
    RESULT_VARIABLE _run_result
    TIMEOUT 300)
file(WRITE "${WORK_DIR}/run.log" "${_run_out}\n${_run_err}")
message("${_run_out}")
if (NOT _run_result EQUAL 0)
    message(FATAL_ERROR "run_tests.gd exited ${_run_result}:\n${_run_err}")
endif()
