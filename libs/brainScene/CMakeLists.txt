# brainScene: the DCC binding. A brain compiled on the fly against the live,
# USD-bound rigExec evaluator (RigExecRigEvaluator) of a rig on an open
# stage, ticked against it, with direct manipulation through rigExec's
# interactive overrides; and the one-step bake of a rig and its brains.
# Added by the root only under USDBRAIN_WITH_RIGEXEC_USD, with a rigExec
# package that has rigExec::rigExecScene.
#
# USD-bound, like brainLoader: never part of the USD-free band and never
# linked into brain_c. authoring.cpp is the only file that writes a stage.
add_library(brainScene STATIC
    authoring.cpp
    bake.cpp
    bakeTool.cpp
    liveRig.cpp
    sceneBrain.cpp)
target_include_directories(brainScene PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/libs>)
target_link_libraries(brainScene
    PUBLIC brainLoader brainRig brainRuntime brainBinary
           rigExec::rigExecScene rigExec::rigExecBake rigExec::rigExecRuntime
           usd usdGeom sdf tf vt gf
    PRIVATE rigExec::rigExecBuiltins plug)
brain_loader_apply_flags(brainScene)

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
