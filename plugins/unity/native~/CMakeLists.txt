# The Unity package's native library is the usdBrain package's brain_rig_c:
# brain_c.h and the rig bridge brain_rig_c.h in one shared library that
# exports their brain_* functions and nothing else, built and tested in
# the usdBrain repository (docs/c-api.md, "The rig bridge"). This project
# compiles nothing; it stages that library and rigExec's two shared
# libraries (rigExecBuiltins, rigExecOpCore), which it loads from its own
# directory ($ORIGIN, @loader_path, or the DLL's own directory on Windows),
# into one folder for Plugins/<platform>.
#
#   cmake -S "plugins/unity/native~" -B build/unity-native \
#         -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>"
#   cmake --build build/unity-native       # copies into build/unity-native/lib
#   cmake --install build/unity-native --prefix <out>
cmake_minimum_required(VERSION 3.24)
project(usdbrain_unity VERSION 0.1.0 LANGUAGES NONE)

find_package(usdBrain CONFIG REQUIRED)
if (NOT TARGET usdBrain::brain_rig_c)
    message(FATAL_ERROR
        "the Unity package needs usdBrain::brain_rig_c: a usdBrain package built "
        "with USDBRAIN_WITH_RIGEXEC=ON")
endif()
find_package(rigExec CONFIG REQUIRED)

set(USDBRAIN_UNITY_LIBRARIES
    "$<TARGET_FILE:usdBrain::brain_rig_c>"
    "$<TARGET_FILE:rigExec::rigExecBuiltins>"
    "$<TARGET_FILE:rigExec::rigExecOpCore>")
get_target_property(_brain_includes usdBrain::brain_rig_c INTERFACE_INCLUDE_DIRECTORIES)
find_file(USDBRAIN_UNITY_RIG_C_HEADER brain_rig_c.h PATHS ${_brain_includes} NO_DEFAULT_PATH)
find_file(USDBRAIN_UNITY_C_HEADER brain_c.h PATHS ${_brain_includes} NO_DEFAULT_PATH)

# The three files, side by side, where a test or the editor can load them.
set(USDBRAIN_UNITY_LIB_DIR "${CMAKE_CURRENT_BINARY_DIR}/lib" CACHE INTERNAL "")
add_custom_target(usdbrain_unity ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${USDBRAIN_UNITY_LIB_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${USDBRAIN_UNITY_LIBRARIES}
            "${USDBRAIN_UNITY_LIB_DIR}"
    COMMENT "usdbrain_unity: staging brain_rig_c and rigExec's shared libraries"
    VERBATIM)

install(FILES ${USDBRAIN_UNITY_LIBRARIES} DESTINATION .)
install(FILES "${USDBRAIN_UNITY_C_HEADER}" "${USDBRAIN_UNITY_RIG_C_HEADER}"
    DESTINATION include)
