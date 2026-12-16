# braintrace: the .braintrace command line. USD-free.
add_executable(braintrace main.cpp)
brain_apply_flags(braintrace)
target_link_libraries(braintrace PRIVATE brainTrace)
if (USDBRAIN_INSTALL)
    include(GNUInstallDirs)
    install(TARGETS braintrace RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if (USDBRAIN_BUILD_TESTS AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
