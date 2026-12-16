# brainbake: bakes a rig and compiles its brains against the fresh bake, in
# one step from the stage. USD-bound; added by the root only under
# USDBRAIN_WITH_RIGEXEC_USD.
add_executable(brainbake main.cpp)
brain_loader_apply_flags(brainbake)
target_link_libraries(brainbake PRIVATE brainScene)
# rigExec's plugins and the usdBrain schema plugin as this build found them,
# so that a brainbake run from a build tree needs no PXR_PLUGINPATH_NAME.
list(JOIN rigExec_PLUGINPATHS "," _brainbake_plugin_paths)
target_compile_definitions(brainbake PRIVATE
    "BRAINBAKE_SOURCE_PLUGIN_DIR=\"${BRAINLOADER_SCHEMA_PLUGIN_DIR}\""
    "BRAINBAKE_RIGEXEC_PLUGINPATHS=\"${_brainbake_plugin_paths}\"")
set_target_properties(brainbake PROPERTIES
    BUILD_RPATH "${rigExec_LIBRARY_DIR};${rigExec_USD_INSTALL_DIR}/lib")
if (USDBRAIN_INSTALL)
    include(GNUInstallDirs)
    install(TARGETS brainbake RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
