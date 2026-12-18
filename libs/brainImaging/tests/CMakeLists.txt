# The brainImaging test: a brain's tap loop through rigExec's imaging chain,
# on brainScene's fixtures. Needs rigExec's plugins (rigExecImaging among
# them), the usdBrain schema plugin and this build's brainImaging plugin.
list(JOIN rigExec_PLUGINPATHS ":" _brainImaging_rigexec_plugins)
add_executable(brainImagingTest testBrainImaging.cpp)
brain_loader_apply_flags(brainImagingTest)
target_link_libraries(brainImagingTest PRIVATE brainImaging)
set_target_properties(brainImagingTest PROPERTIES
    BUILD_RPATH "${rigExec_LIBRARY_DIR};${rigExec_USD_INSTALL_DIR}/lib")
add_test(NAME brainImaging
    COMMAND brainImagingTest
            "${PROJECT_SOURCE_DIR}/libs/brainScene/tests/fixtures")
set_tests_properties(brainImaging PROPERTIES
    ENVIRONMENT "PXR_PLUGINPATH_NAME=${BRAINLOADER_SCHEMA_PLUGIN_DIR}:${_brainImaging_rigexec_plugins}:${BRAIN_IMAGING_PLUGIN_DIR}"
    LABELS brainScene)
