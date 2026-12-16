# brainTrace: debugger recordings (.braintrace). USD-free.
add_library(brainTrace STATIC
    codec.cpp
    recorder.cpp
    reader.cpp
    verify.cpp
    script.cpp)
brain_apply_flags(brainTrace)
target_link_libraries(brainTrace PUBLIC brainRuntime brainBinary)
if (USDBRAIN_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
