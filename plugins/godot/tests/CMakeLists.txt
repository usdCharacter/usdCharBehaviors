# Unit tests of the engine-independent core, against the installed
# brain_c and rigExec. The assets come from make_fixtures, which compiles
# them through usdBrain's C++ API (a test-only dependency).

set(USDBRAIN_GODOT_RIG_FIXTURE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec"
    CACHE FILEPATH "usdRig's tutorial rolling ball, baked to .rigexec")
set(USDBRAIN_GODOT_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures" PARENT_SCOPE)
set(USDBRAIN_GODOT_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
file(MAKE_DIRECTORY "${USDBRAIN_GODOT_FIXTURE_DIR}")

foreach (_target brainCompile brainBinary brainRig)
    if (NOT TARGET usdBrain::${_target})
        message(FATAL_ERROR "the tests need usdBrain::${_target} from the usdBrain package")
    endif()
endforeach()

add_executable(usdbrain_godot_make_fixtures make_fixtures.cpp)
target_compile_options(usdbrain_godot_make_fixtures PRIVATE ${USDBRAIN_GODOT_WARNINGS})
target_link_libraries(usdbrain_godot_make_fixtures PRIVATE
    usdBrain::brainCompile usdBrain::brainBinary usdBrain::brainRig
    rigExec::rigExecRuntime rigExec::rigExecBinary rigExec::rigExecBuiltins)

add_executable(usdbrain_godot_tests
    test_main.cpp
    test_fixed_step.cpp
    test_xform.cpp
    test_bindings.cpp
    test_character.cpp
    test_rig.cpp)
target_compile_options(usdbrain_godot_tests PRIVATE ${USDBRAIN_GODOT_WARNINGS})
target_link_libraries(usdbrain_godot_tests PRIVATE usdbrain_godot_core)
target_compile_definitions(usdbrain_godot_tests PRIVATE
    USDBRAIN_GODOT_FIXTURE_DIR="${USDBRAIN_GODOT_FIXTURE_DIR}")

add_test(NAME godotMakeFixtures
    COMMAND usdbrain_godot_make_fixtures "${USDBRAIN_GODOT_RIG_FIXTURE}"
            "${USDBRAIN_GODOT_FIXTURE_DIR}")
set_tests_properties(godotMakeFixtures PROPERTIES FIXTURES_SETUP godotFixtures)
foreach (_suite fixedStep xform bindings character rollbackAndDeterminism rig)
    add_test(NAME godotCore.${_suite} COMMAND usdbrain_godot_tests ${_suite})
    set_tests_properties(godotCore.${_suite} PROPERTIES FIXTURES_REQUIRED godotFixtures)
endforeach()
