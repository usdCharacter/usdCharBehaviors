// The format 1 to 2 upgrade, end to end. tests/fixtures/example_v1.brainexec
// is the worked example as the last format 1 tree compiled and wrote it.
// Read by this tree it must be the program this tree compiles from the
// same description, field for field, with every format 2 field at its
// default; and both must drive a host exactly as the format 1 tree did:
// the digest of the golden script's rig, event, capsule and sensor calls
// below was computed by that tree, before format 2 existed.
#include "goldenScript.h"
#include "programCompare.h"

#include "brainBinary/binary.h"

#include <cinttypes>
#include <string>
#include <vector>

using namespace e2e;

namespace {

// FNV-1a 64 of the host log of the golden script (600 ticks, 2645 lines,
// "tick N" lines included) as the format 1 tree produced it.
const uint64_t kFormat1LogDigest = 0xee6a627118d50820ull;
const size_t kFormat1LogLines = 2645;

bool
LoadFile(const char *path, std::vector<uint8_t> *bytes)
{
    std::FILE *file = std::fopen(path, "rb");
    if (!file)
        return false;
    uint8_t buffer[4096];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
        bytes->insert(bytes->end(), buffer, buffer + n);
    std::fclose(file);
    return true;
}

/// The golden script on \p program. Returns the log without the lines
/// format 2 added (release reports), which format 1 could not make.
std::vector<std::string>
RunLog(const ExampleBrain &e, const std::shared_ptr<const Program> &program,
       std::vector<uint8_t> *finalState, size_t *releases)
{
    auto runner = CppRunner::Create(program, program->seed);
    CHECK(runner);
    if (!runner)
        return {};
    Xorshift rng(kGoldenScriptSeed);
    std::vector<DragScript> drags = GoldenDrags();
    for (uint64_t tick = 1; tick <= kGoldenTicks; ++tick) {
        GoldenFeed(e, runner.get(), &rng, &drags);
        runner->Tick();
    }
    *finalState = runner->Snapshot();
    std::vector<std::string> lines;
    for (const std::string &line : runner->log.lines) {
        if (line.compare(0, 9, "released ") == 0)
            ++*releases;
        else
            lines.push_back(line);
    }
    return lines;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("usage: brainE2EUpgrade <example_v1.brainexec>\n");
        return 2;
    }
    std::vector<uint8_t> v1;
    CHECK(LoadFile(argv[1], &v1));
    uint32_t version = 0;
    CHECK(PeekFormatVersion(v1.data(), v1.size(), &version) && version == 1);

    std::string error;
    auto upgraded = std::make_shared<Program>();
    CHECK_MSG(ReadProgram(v1.data(), v1.size(), upgraded.get(), &error), "%s",
              error.c_str());

    const ExampleBrain e = BuildExampleBrain();
    const std::shared_ptr<const Program> compiled = CompileDesc(e.desc);
    CHECK(compiled);
    if (!compiled || Failures())
        return Finish("brainE2EUpgrade");

    // The same program, and so the same file.
    std::string where;
    CHECK_MSG(SamePrograms(*upgraded, *compiled, &where), "differ in %s",
              where.c_str());
    std::vector<uint8_t> fromUpgraded, fromCompiled;
    CHECK(WriteProgram(*upgraded, &fromUpgraded, &error));
    CHECK(WriteProgram(*compiled, &fromCompiled, &error));
    CHECK(fromUpgraded == fromCompiled);
    CHECK(PeekFormatVersion(fromUpgraded.data(), fromUpgraded.size(), &version) &&
          version == kBrainFormatVersion);

    // The same run, and the run of the format 1 tree.
    std::vector<uint8_t> stateUpgraded, stateCompiled;
    size_t releasesUpgraded = 0, releasesCompiled = 0;
    const std::vector<std::string> logUpgraded =
        RunLog(e, upgraded, &stateUpgraded, &releasesUpgraded);
    const std::vector<std::string> logCompiled =
        RunLog(e, compiled, &stateCompiled, &releasesCompiled);
    CHECK(logUpgraded == logCompiled);
    CHECK(stateUpgraded == stateCompiled); // snapshots are interchangeable
    CHECK(releasesUpgraded == releasesCompiled && releasesUpgraded > 5);
    uint64_t digest = kFnvBasis;
    for (const std::string &line : logUpgraded)
        digest = Fnv(line, digest);
    if (digest != kFormat1LogDigest || logUpgraded.size() != kFormat1LogLines)
        std::printf("host log: %zu lines, digest 0x%016" PRIx64 "\n",
                    logUpgraded.size(), digest);
    CHECK(logUpgraded.size() == kFormat1LogLines);
    CHECK(digest == kFormat1LogDigest);

    // A brain made from the upgraded program takes a snapshot of one made
    // from the compiled program: they are one program.
    {
        auto a = CppRunner::Create(upgraded, upgraded->seed);
        CHECK(a && a->Restore(stateCompiled));
    }
    return Finish("brainE2EUpgrade");
}
