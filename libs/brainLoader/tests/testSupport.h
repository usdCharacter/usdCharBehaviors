#ifndef BRAIN_LOADER_TESTS_TEST_SUPPORT_H
#define BRAIN_LOADER_TESTS_TEST_SUPPORT_H

/// Shared by the brainLoader tests: a check macro, stages from text, and
/// diagnostic lookups. Header-only.

#include "brainLoader/loader.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/stage.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace loaderTest {

inline int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++loaderTest::failures;                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        const auto _a = (a);                                                 \
        const auto _b = (b);                                                 \
        if (!(_a == _b)) {                                                   \
            ++loaderTest::failures;                                          \
            std::printf("FAIL %s:%d: %s (%lld) != %s (%lld)\n", __FILE__,    \
                        __LINE__, #a, (long long)_a, #b, (long long)_b);     \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (failures)
        std::printf("%s: %d check(s) FAILED\n", name, failures);
    else
        std::printf("%s: ok\n", name);
    return failures ? 1 : 0;
}

/// An anonymous layer holding \p text; null, with a message, when the
/// text does not parse.
inline pxr::SdfLayerRefPtr
LayerFromText(const std::string &text)
{
    pxr::SdfLayerRefPtr layer = pxr::SdfLayer::CreateAnonymous(".usda");
    if (!layer->ImportFromString(text)) {
        std::printf("the layer text does not parse:\n%s\n", text.c_str());
        return nullptr;
    }
    return layer;
}

inline pxr::UsdStageRefPtr
StageFromText(const std::string &text)
{
    const pxr::SdfLayerRefPtr layer = LayerFromText(text);
    return layer ? pxr::UsdStage::Open(layer) : nullptr;
}

/// \p text with its one occurrence of \p find replaced; fails the test
/// when \p find occurs any other number of times.
inline std::string
Replaced(const std::string &text, const std::string &find,
         const std::string &replacement)
{
    const size_t at = text.find(find);
    if (at == std::string::npos ||
        text.find(find, at + 1) != std::string::npos) {
        ++failures;
        std::printf("FAIL: \"%s\" does not occur exactly once\n", find.c_str());
        return text;
    }
    std::string out = text;
    out.replace(at, find.size(), replacement);
    return out;
}

inline void
Print(const std::vector<brainLoader::LoadDiagnostic> &diagnostics)
{
    for (const brainLoader::LoadDiagnostic &diagnostic : diagnostics)
        std::printf("    %s\n",
                    brainLoader::FormatDiagnostic(diagnostic).c_str());
}

/// True when a diagnostic of \p severity and \p code is about \p path
/// (prim or property; empty matches any) and its message holds \p part.
inline bool
Has(const std::vector<brainLoader::LoadDiagnostic> &diagnostics,
    brainLoader::Severity severity, const std::string &code,
    const std::string &path = std::string(),
    const std::string &part = std::string())
{
    for (const brainLoader::LoadDiagnostic &diagnostic : diagnostics)
        if (diagnostic.severity == severity && diagnostic.code == code &&
            (path.empty() || diagnostic.path.GetString() == path) &&
            diagnostic.message.find(part) != std::string::npos)
            return true;
    return false;
}

inline size_t
Count(const std::vector<brainLoader::LoadDiagnostic> &diagnostics,
      brainLoader::Severity severity)
{
    size_t count = 0;
    for (const brainLoader::LoadDiagnostic &diagnostic : diagnostics)
        count += diagnostic.severity == severity;
    return count;
}

inline bool
ReadFile(const std::string &path, std::string *text)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        std::printf("cannot open %s\n", path.c_str());
        return false;
    }
    text->assign(std::istreambuf_iterator<char>(stream),
                 std::istreambuf_iterator<char>());
    return true;
}

} // namespace loaderTest

#endif
