# The exported symbols of the shared library: every defined dynamic
# symbol must be part of the C API (brain_*). Needs nm, so not on Windows.
# The C99 driver of the API lives in tests/ (brainE2ECApi.c), beside the
# program that writes the .brainexec it loads.
if (NOT WIN32)
    find_program(USDBRAIN_NM NAMES nm)
    if (USDBRAIN_NM)
        add_test(NAME brainCApiSymbols
            COMMAND ${CMAKE_COMMAND}
                "-DNM=${USDBRAIN_NM}"
                "-DLIBRARY=$<TARGET_FILE:brain_c>"
                "-DHEADER=${PROJECT_SOURCE_DIR}/capi/brain_c.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/checkSymbols.cmake")
    endif()
endif()
