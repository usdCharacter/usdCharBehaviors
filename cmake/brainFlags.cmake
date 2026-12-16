# Flags every USD-free brain target takes. Determinism is bit for bit, so
# the compiler may not contract a*b+c into an fma or reorder float math.
function(brain_apply_flags target)
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/libs>
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/capi>
        $<INSTALL_INTERFACE:include>)
    if (MSVC)
        target_compile_options(${target} PRIVATE /W4 /fp:precise)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -ffp-contract=off -fno-fast-math)
    endif()
endfunction()
