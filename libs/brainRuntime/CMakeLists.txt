add_library(brainRuntime STATIC
    runtime.cpp
    tick.cpp
    rig.cpp
    snapshot.cpp)
brain_apply_flags(brainRuntime)
target_link_libraries(brainRuntime PUBLIC brainBinary brainOps)
if (USDBRAIN_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
