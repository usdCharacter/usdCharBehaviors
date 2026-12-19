# The brainLoader tests. Each runs with the schema plugin of this checkout
# registered through PXR_PLUGINPATH_NAME.
set(_brainLoader_examples "${PROJECT_SOURCE_DIR}/examples")
set(_brainLoader_fixtures "${PROJECT_SOURCE_DIR}/libs/brainRig/tests/fixtures")
set(_brainLoader_env
    "PXR_PLUGINPATH_NAME=${BRAINLOADER_SCHEMA_PLUGIN_DIR}")

function(brain_loader_test name)
    add_executable(${name}Test ${ARGN})
    brain_loader_apply_flags(${name}Test)
    target_link_libraries(${name}Test PRIVATE brainLoader usd sdf tf vt gf)
    if (TARGET brainRuntime)
        target_link_libraries(${name}Test PRIVATE brainRuntime)
    endif()
    if (TARGET brainRig)
        target_link_libraries(${name}Test PRIVATE
            brainRig rigExec::rigExecRuntime rigExec::rigExecBuiltins)
        set_target_properties(${name}Test PROPERTIES
            BUILD_RPATH "${rigExec_LIBRARY_DIR}")
    endif()
endfunction()

function(brain_loader_add_test name)
    add_test(NAME ${name} COMMAND ${name}Test ${ARGN})
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "${_brainLoader_env}" LABELS brainLoader)
endfunction()

brain_loader_test(brainLoaderSchemaTokens testSchemaTokens.cpp)
brain_loader_add_test(brainLoaderSchemaTokens
    "${BRAINLOADER_SCHEMA_PLUGIN_DIR}/generatedSchema.usda")

brain_loader_test(brainLoaderResolver testResolver.cpp)
brain_loader_add_test(brainLoaderResolver
    "${_brainLoader_fixtures}/tutorial_rolling_ball.rigexec"
    "${_brainLoader_examples}/ik/two_bone_ik_taps.rigexec")

brain_loader_test(brainLoaderDiagnostics testDiagnostics.cpp)
brain_loader_add_test(brainLoaderDiagnostics)

brain_loader_test(brainLoaderDeterminism testDeterminism.cpp)
brain_loader_add_test(brainLoaderDeterminism
    "${_brainLoader_examples}/hero/hero_brain.usda"
    "${_brainLoader_examples}/hero/hero_rig_table.json"
    "${_brainLoader_examples}/guard/guard.usda"
    "${_brainLoader_examples}/guard/guard_rig_table.json"
    "${_brainLoader_examples}/hero/hero_blend.usda"
    "${_brainLoader_examples}/hero/hero_blend_rig_table.json"
    "${_brainLoader_examples}/robot/g1_safety.usda"
    "${_brainLoader_examples}/robot/g1_rig_table.json")

# The tests below run the compiled programs, so they need brainRuntime.
if (TARGET brainRuntime)
    brain_loader_test(brainLoaderHero testHero.cpp)
    brain_loader_add_test(brainLoaderHero
        "${_brainLoader_examples}/hero/hero_brain.usda"
        "${_brainLoader_examples}/hero/hero_rig_table.json"
        "${_brainLoader_examples}/hero/hero_dcc.usda")

    brain_loader_test(brainLoaderBlend testBlend.cpp)
    brain_loader_add_test(brainLoaderBlend
        "${_brainLoader_examples}/hero/hero_blend.usda"
        "${_brainLoader_examples}/hero/hero_blend_rig_table.json")

    brain_loader_test(brainLoaderGuard testGuard.cpp)
    brain_loader_add_test(brainLoaderGuard
        "${_brainLoader_examples}/guard/guard.usda"
        "${_brainLoader_examples}/guard/guard_rig_table.json"
        "${_brainLoader_examples}/robot/g1_safety.usda"
        "${_brainLoader_examples}/robot/g1_rig_table.json")

    brain_loader_test(brainLoaderTownNpc testTownNpc.cpp)
    brain_loader_add_test(brainLoaderTownNpc
        "${_brainLoader_examples}/town/town_npc.usda"
        "${_brainLoader_examples}/town/biped_rig_table.json")

    brain_loader_test(brainLoaderTownUsdview testTownUsdview.cpp)
    brain_loader_add_test(brainLoaderTownUsdview
        "${_brainLoader_examples}/usdview/town_npc_usdview.usda"
        "${_brainLoader_examples}/usdview/town_set.usda"
        "${_brainLoader_examples}/usdview/biped_rig_table.json")

    if (TARGET brainRobot)
        brain_loader_test(brainLoaderRobot testRobot.cpp)
        target_link_libraries(brainLoaderRobotTest PRIVATE brainRobot)
        brain_loader_add_test(brainLoaderRobot
            "${_brainLoader_examples}/robot/g1_safety.usda"
            "${_brainLoader_examples}/robot/g1_rig_table.json")
    endif()

    if (TARGET brainRig)
        brain_loader_test(brainLoaderRealRigs testRealRigs.cpp)
        brain_loader_add_test(brainLoaderRealRigs
            "${_brainLoader_examples}/ik/ik_brain.usda"
            "${_brainLoader_examples}/ik/two_bone_ik_taps.rigexec"
            "${_brainLoader_examples}/layers/layers_brain.usda"
            "${_brainLoader_examples}/layers/anim_layers.rigexec")

        brain_loader_test(brainLoaderBall testBall.cpp)
        brain_loader_add_test(brainLoaderBall
            "${_brainLoader_examples}/ball/ball_brain.usda"
            "${_brainLoader_fixtures}/tutorial_rolling_ball.rigexec")

        brain_loader_test(brainLoaderBallController testBallController.cpp)
        brain_loader_add_test(brainLoaderBallController
            "${_brainLoader_examples}/ball/ball_controller.usda"
            "${_brainLoader_fixtures}/tutorial_rolling_ball.rigexec")
    endif()
endif()

# The negative layers brainLoaderDiagnostics checks, written out for the
# validator cross-check that tools/brainc/tests registers.
set(BRAINLOADER_NEGATIVE_CASES_DIR "${CMAKE_CURRENT_BINARY_DIR}/negativeCases"
    CACHE INTERNAL "Where brainLoaderWriteNegativeCases writes its layers")
add_test(NAME brainLoaderWriteNegativeCases
    COMMAND brainLoaderDiagnosticsTest --write
            "${BRAINLOADER_NEGATIVE_CASES_DIR}")
set_tests_properties(brainLoaderWriteNegativeCases PROPERTIES
    ENVIRONMENT "${_brainLoader_env}" LABELS brainLoader
    FIXTURES_SETUP brainLoaderNegativeCases)
