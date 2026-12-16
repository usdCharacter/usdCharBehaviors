# Self-test of cmake/checkNoUsdHeaders.cmake: the scanner must fail on a
# planted violation and pass when the words appear only in comments.
#
#   cmake -DBRAIN_WORK_DIR=<scratch dir> -P cmake/checkNoUsdHeadersSelfTest.cmake

cmake_minimum_required(VERSION 3.20)

if (NOT DEFINED BRAIN_WORK_DIR)
    message(FATAL_ERROR "pass -DBRAIN_WORK_DIR=<scratch directory>")
endif()
set(_scanner "${CMAKE_CURRENT_LIST_DIR}/checkNoUsdHeaders.cmake")
set(_root "${BRAIN_WORK_DIR}/boundarySelfTest")
file(REMOVE_RECURSE "${_root}")

set(_failures 0)

# Writes one file into a fresh case directory, scans it, and compares the
# outcome: EXPECT is "clean" or the text a violation line must contain.
function(brain_case name expect content)
    set(_dir "${_root}/${name}")
    file(MAKE_DIRECTORY "${_dir}/lib")
    file(WRITE "${_dir}/lib/planted.h" "${content}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DBRAIN_SCAN_ROOT=${_dir}" -DBRAIN_SCAN_DIRS=lib
                -P "${_scanner}"
        RESULT_VARIABLE _status
        OUTPUT_VARIABLE _out
        ERROR_VARIABLE _out)
    set(_ok TRUE)
    if (expect STREQUAL "clean")
        if (NOT _status EQUAL 0)
            set(_ok FALSE)
        endif()
    else()
        string(FIND "${_out}" "${expect}" _found)
        if (_status EQUAL 0 OR _found EQUAL -1)
            set(_ok FALSE)
        endif()
    endif()
    if (_ok)
        message(STATUS "ok   ${name}")
    else()
        message(STATUS "FAIL ${name}: expected '${expect}', status ${_status}\n${_out}")
        math(EXPR _n "${_failures} + 1")
        set(_failures ${_n} PARENT_SCOPE)
    endif()
endfunction()

# --- must fail, with the right file:line ---
brain_case(includeAngle "lib/planted.h:2: includes an OpenUSD header"
"#include <vector>\n#include <pxr/usd/usd/stage.h>\n")
brain_case(includeQuote "lib/planted.h:1: includes an OpenUSD header"
"#include \"pxr/base/tf/token.h\"\n")
brain_case(includeSpaced "lib/planted.h:3: includes an OpenUSD header"
"// first\n\n  #  include   <pxr/base/vt/value.h>\n")
brain_case(identifier "lib/planted.h:3: names the OpenUSD type SdfPath"
"struct A {\n    int x; // fine\n    SdfPath path;\n};\n")
brain_case(identifierQualified "lib/planted.h:1: names the OpenUSD type UsdPrim"
"void F(const pxr::UsdPrim &prim);\n")
brain_case(afterBlockComment "lib/planted.h:3: names the OpenUSD type TfToken"
"/* a block\n   that ends here */ int a;\nTfToken t; /* trailing */\n")
brain_case(afterCommentOnLine "lib/planted.h:1: names the OpenUSD type VtValue"
"/* UsdStage */ VtValue v; // SdfPath\n")
brain_case(slashesInString "lib/planted.h:1: names the OpenUSD type UsdStage"
"const char *u = \"http://example\"; UsdStage *s;\n")
brain_case(escapedQuoteInString "lib/planted.h:1: names the OpenUSD type UsdStage"
"const char *u = \"a \\\" // b\"; UsdStage *s;\n")
brain_case(quoteCharLiteral "lib/planted.h:1: names the OpenUSD type TfToken"
"char q = '\"'; TfToken t; char r = '\"';\n")
brain_case(bracketsAndSemicolons "lib/planted.h:2: names the OpenUSD type SdfPath"
"int a[3] = {1, 2, 3}; int b[2];\nint c[1]; SdfPath p; // ]\n")
brain_case(macroContinuation "lib/planted.h:3: names the OpenUSD type UsdPrim"
"#define M(x) \\\n    do { \\\n        UsdPrim p; \\\n    } while (0)\n")

# --- must pass ---
brain_case(wordsInLineComments clean
"/// USD-free. No OpenUSD header: not SdfPath, TfToken, VtValue,\n// UsdStage or UsdPrim; never #include <pxr/usd/usd/stage.h>.\nint x;\n")
brain_case(wordsInBlockComment clean
"/* The loader turns an SdfPath into an index.\n * #include \"pxr/usd/sdf/path.h\"\n * UsdStage, UsdPrim, TfToken, VtValue */\nint x;\n")
brain_case(longerIdentifiers clean
"struct MyUsdPrimLike {}; int SdfPathCount; int kTfTokens; int notVtValue_;\n")
brain_case(proseWords clean
"const char *note = \"USD-free; OpenUSD is on the other side; pxr is a word\";\n")
brain_case(commentOpenerInString clean
"const char *a = \"/*\"; int b; // UsdStage\nconst char *c = \"*/\";\n")
brain_case(otherIncludes clean
"#include <cstdint>\n#include \"brainBinary/value.h\"\n#include \"mypxr/thing.h\"\n")
brain_case(emptyFile clean "")

# A directory that does not exist is skipped, not an error.
execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DBRAIN_SCAN_ROOT=${_root}" -DBRAIN_SCAN_DIRS=noSuchDir
            -P "${_scanner}"
    RESULT_VARIABLE _status OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
if (_status EQUAL 0)
    message(STATUS "ok   missingDirectory")
else()
    message(STATUS "FAIL missingDirectory: ${_out}")
    math(EXPR _failures "${_failures} + 1")
endif()

file(REMOVE_RECURSE "${_root}")
if (_failures GREATER 0)
    message(FATAL_ERROR "boundary check self-test: ${_failures} case(s) failed")
endif()
message(STATUS "boundary check self-test passed")
