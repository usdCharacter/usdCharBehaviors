add_library(brainOps STATIC ops.cpp)
brain_apply_flags(brainOps)
# The registry is guarded by a std::shared_mutex.
target_link_libraries(brainOps PUBLIC Threads::Threads)
if (USDBRAIN_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
