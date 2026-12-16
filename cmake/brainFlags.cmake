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
        # Outside Release and MinSizeRel, libstdc++ checks every vector
        # index, front(), back() and iterator dereference it can and aborts
        # on a bad one, as MSVC's debug iterators do. The macro changes no
        # layout, so objects built with and without it link together;
        # other standard libraries ignore it.
        target_compile_definitions(${target} PRIVATE
            $<$<NOT:$<CONFIG:Release,MinSizeRel>>:_GLIBCXX_ASSERTIONS>)
    endif()
endfunction()
