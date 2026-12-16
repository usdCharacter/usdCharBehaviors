# brainc: compiles the brains of a USD stage to .brainexec files.
# USD-bound; added by the root only under USDBRAIN_WITH_USD.
add_executable(brainc main.cpp)
brain_loader_apply_flags(brainc)
target_link_libraries(brainc PRIVATE brainLoader usd sdf tf arch)
# The schema plugin of this checkout, so that a brainc run from a build
# tree needs no PXR_PLUGINPATH_NAME. An installed brainc looks in
# <prefix>/plugin/usdBrain/resources first.
target_compile_definitions(brainc PRIVATE
    "BRAINC_SOURCE_PLUGIN_DIR=\"${BRAINLOADER_SCHEMA_PLUGIN_DIR}\"")
if (TARGET brainRig)
    # The rigExec SDK's shared libraries, found without LD_LIBRARY_PATH.
    set_target_properties(brainc PROPERTIES
        BUILD_RPATH "${rigExec_LIBRARY_DIR}")
endif()
if (USDBRAIN_INSTALL)
    include(GNUInstallDirs)
    install(TARGETS brainc RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
