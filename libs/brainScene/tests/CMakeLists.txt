# The brainScene tests: the live binding, direct manipulation and commits,
# live-vs-baked equivalence and replay, on usdRig's fixture stages
# (fixtures/) with brain layers over them. They need rigExec's schema and
# op plugins and the usdBrain schema plugin, through PXR_PLUGINPATH_NAME.
list(JOIN rigExec_PLUGINPATHS ":" _brainScene_rigexec_plugins)
set(_brainScene_env
    "PXR_PLUGINPATH_NAME=${BRAINLOADER_SCHEMA_PLUGIN_DIR}:${_brainScene_rigexec_plugins}")
set(_brainScene_fixtures "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

function(brain_scene_add_test name source)
    add_executable(${name}Test ${source})
    brain_loader_apply_flags(${name}Test)
    target_link_libraries(${name}Test PRIVATE brainScene)
    set_target_properties(${name}Test PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR};${rigExec_USD_INSTALL_DIR}/lib")
    add_test(NAME ${name} COMMAND ${name}Test "${_brainScene_fixtures}")
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "${_brainScene_env}" LABELS brainScene)
endfunction()

brain_scene_add_test(brainSceneLive testLive.cpp)
brain_scene_add_test(brainSceneDrag testDrag.cpp)
brain_scene_add_test(brainSceneEquivalence testEquivalence.cpp)
brain_scene_add_test(brainSceneReplay testReplay.cpp)
