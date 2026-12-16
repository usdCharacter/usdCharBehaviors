/// The upgrader. The mechanism is driven with test steps through
/// binaryInternal.h, and the one real step, format 1 to 2, with a file
/// the version 1 writer made: tests/fixtures/example_v1.brainexec, the
/// worked example as the last format 1 tree compiled and wrote it.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;
using internal::UpgradeStep;

namespace {

int g_calls = 0;

// A made-up "version 0": the current payload behind a 4-byte tag. Its
// chain to the current version is StripTag, then Identity for every
// version in between.
bool
StripTag(const std::vector<uint8_t> &payload, std::vector<uint8_t> *upgraded,
         std::string *error)
{
    ++g_calls;
    if (payload.size() < 4 || std::memcmp(payload.data(), "OLD!", 4) != 0) {
        *error = "the OLD! tag is missing";
        return false;
    }
    upgraded->assign(payload.begin() + 4, payload.end());
    return true;
}

bool
Identity(const std::vector<uint8_t> &payload, std::vector<uint8_t> *upgraded,
         std::string *)
{
    *upgraded = payload;
    return true;
}

bool
AlwaysFails(const std::vector<uint8_t> &, std::vector<uint8_t> *, std::string *error)
{
    ++g_calls;
    *error = "this step always fails";
    return false;
}

bool
FailsSilently(const std::vector<uint8_t> &, std::vector<uint8_t> *, std::string *)
{
    return false;
}

bool
MakesGarbage(const std::vector<uint8_t> &, std::vector<uint8_t> *upgraded, std::string *)
{
    upgraded->assign(40, 0xff);
    return true;
}

// Steps that append their source version, to observe order.
template <uint8_t N>
bool
Append(const std::vector<uint8_t> &payload, std::vector<uint8_t> *upgraded, std::string *)
{
    *upgraded = payload;
    upgraded->push_back(N);
    return true;
}

std::vector<uint8_t>
OldImage(const Program &program)
{
    std::vector<uint8_t> image;
    CHECK(WriteProgram(program, &image, nullptr));
    std::vector<uint8_t> payload = {'O', 'L', 'D', '!'};
    payload.insert(payload.end(), image.begin() + internal::kHeaderSize,
                   image.end() - internal::kChecksumSize);
    std::vector<uint8_t> old;
    CHECK(internal::WrapPayload(0, payload, &old, nullptr));
    return old;
}

void
TestReadThroughUpgrader()
{
    const Program rich = BuildRichProgram();
    const std::vector<uint8_t> old = OldImage(rich);
    uint32_t version = 9;
    CHECK(PeekFormatVersion(old.data(), old.size(), &version));
    CHECK(version == 0);

    static_assert(kBrainFormatVersion == 2, "one Identity step per version "
                                            "between 1 and the current one");
    const UpgradeStep steps[] = {{0, StripTag}, {1, Identity}};
    Program program;
    std::string error;
    g_calls = 0;
    CHECK(internal::ReadProgramWithUpgraders(old.data(), old.size(), steps, 2,
                                             &program, &error));
    CHECK(error.empty());
    CHECK(g_calls == 1);
    CHECK(program.formatVersion == kBrainFormatVersion);
    std::string where;
    CHECK(ProgramsEqual(rich, program, &where));

    // A file already at the current version does not touch the table.
    std::vector<uint8_t> current;
    CHECK(WriteProgram(rich, &current, nullptr));
    const UpgradeStep traps[] = {{0, AlwaysFails}, {kBrainFormatVersion, AlwaysFails}};
    g_calls = 0;
    CHECK(internal::ReadProgramWithUpgraders(current.data(), current.size(), traps, 2,
                                             &program, &error));
    CHECK(g_calls == 0);

    // The public ReadProgram has no step for version 0.
    program = Program();
    error.clear();
    CHECK(!ReadProgram(old.data(), old.size(), &program, &error));
    CHECK_CONTAINS(error, "no upgrader from format version 0");
    CHECK_CONTAINS(error, ("reads version " + std::to_string(kBrainFormatVersion)).c_str());
    CHECK(program.slots.empty());

    // So has an empty or a null table.
    CHECK(!internal::ReadProgramWithUpgraders(old.data(), old.size(), nullptr, 0,
                                              &program, &error));
    CHECK_CONTAINS(error, "no upgrader");

    // A step that fails names itself and its reason.
    const UpgradeStep failing[] = {{0, AlwaysFails}};
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(old.data(), old.size(), failing, 1,
                                              &program, &error));
    CHECK_CONTAINS(error, "from format version 0 to 1 failed");
    CHECK_CONTAINS(error, "this step always fails");
    CHECK(program.slots.empty());

    // An old file the step cannot make sense of.
    std::vector<uint8_t> untagged;
    CHECK(internal::WrapPayload(0, {1, 2, 3}, &untagged, nullptr));
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(untagged.data(), untagged.size(), steps, 2,
                                              &program, &error));
    CHECK_CONTAINS(error, "the OLD! tag is missing");

    // What a step produces is decoded and validated like any payload.
    const UpgradeStep garbage[] = {{0, MakesGarbage}, {1, Identity}};
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(old.data(), old.size(), garbage, 2,
                                              &program, &error));
    CHECK(!error.empty());
    CHECK(program.slots.empty());

    // The framing is checked before any step runs.
    std::vector<uint8_t> corrupt = old;
    corrupt[corrupt.size() / 2] ^= 1;
    g_calls = 0;
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(corrupt.data(), corrupt.size(), steps, 2,
                                              &program, &error));
    CHECK_CONTAINS(error, "checksum");
    CHECK(g_calls == 0);

    // Truncated old files are refused at every length, as current ones.
    for (size_t n = 0; n < old.size(); ++n) {
        const std::unique_ptr<uint8_t[]> copy = ExactCopy(old.data(), n);
        CHECK(!internal::ReadProgramWithUpgraders(copy.get(), n, steps, 2, &program, nullptr));
    }
}

void
TestUpgradeChain()
{
    // Steps listed out of order are applied in version order.
    const UpgradeStep steps[] = {{5, Append<5>}, {3, Append<3>}, {4, Append<4>},
                                 {3, AlwaysFails}, {9, AlwaysFails}};
    const size_t count = sizeof(steps) / sizeof(steps[0]);
    std::vector<uint8_t> payload = {0xaa};
    std::string error;
    CHECK(internal::UpgradePayload(3, 6, steps, count, &payload, &error));
    CHECK(payload == std::vector<uint8_t>({0xaa, 3, 4, 5}));
    CHECK(error.empty());

    payload = {0xaa};
    CHECK(internal::UpgradePayload(4, 5, steps, count, &payload, &error));
    CHECK(payload == std::vector<uint8_t>({0xaa, 4}));

    // Nothing to do.
    payload = {0xaa};
    CHECK(internal::UpgradePayload(6, 6, steps, count, &payload, &error));
    CHECK(payload == std::vector<uint8_t>({0xaa}));
    CHECK(internal::UpgradePayload(2, 2, nullptr, 0, &payload, nullptr));

    // A gap in the chain: 6 has no step.
    payload = {0xaa};
    error.clear();
    CHECK(!internal::UpgradePayload(3, 8, steps, count, &payload, &error));
    CHECK_CONTAINS(error, "no upgrader from format version 6");
    CHECK_CONTAINS(error, "the file is version 3");
    CHECK_CONTAINS(error, "reads version 8");

    // No step at the start.
    error.clear();
    CHECK(!internal::UpgradePayload(2, 6, steps, count, &payload, &error));
    CHECK_CONTAINS(error, "no upgrader from format version 2");

    // A step with no function counts as missing.
    const UpgradeStep hollow[] = {{1, nullptr}};
    error.clear();
    CHECK(!internal::UpgradePayload(1, 2, hollow, 1, &payload, &error));
    CHECK_CONTAINS(error, "no upgrader from format version 1");

    // A failure in the middle stops the chain.
    const UpgradeStep broken[] = {{3, Append<3>}, {4, AlwaysFails}, {5, Append<5>}};
    error.clear();
    g_calls = 0;
    CHECK(!internal::UpgradePayload(3, 6, broken, 3, &payload, &error));
    CHECK_CONTAINS(error, "from format version 4 to 5 failed: this step always fails");
    CHECK(g_calls == 1);

    const UpgradeStep silent[] = {{0, FailsSilently}};
    error.clear();
    CHECK(!internal::UpgradePayload(0, 1, silent, 1, &payload, &error));
    CHECK_CONTAINS(error, "no reason given");

    // Downgrades and null arguments.
    error.clear();
    CHECK(!internal::UpgradePayload(6, 3, steps, count, &payload, &error));
    CHECK_CONTAINS(error, "down to version 3");
    CHECK(!internal::UpgradePayload(3, 6, steps, count, nullptr, &error));
    CHECK(!internal::UpgradePayload(3, 7, steps, count, &payload, nullptr));
}

void
TestFramingHelpers()
{
    std::vector<uint8_t> image;
    CHECK(internal::WrapPayload(3, {}, &image, nullptr));
    CHECK(image.size() == internal::kMinImageSize);
    uint32_t version = 0;
    CHECK(PeekFormatVersion(image.data(), image.size(), &version));
    CHECK(version == 3);
    CHECK(!internal::WrapPayload(3, {}, nullptr, nullptr));

    std::vector<uint8_t> tiny(internal::kMinImageSize - 1, 0);
    CHECK(!internal::SealImage(&tiny));
    CHECK(!internal::SealImage(nullptr));

    // An empty current-version payload is framed correctly but holds no
    // program.
    CHECK(internal::WrapPayload(kBrainFormatVersion, {}, &image, nullptr));
    Program program;
    std::string error;
    CHECK(!ReadExact(image, &program, &error));
    CHECK_CONTAINS(error, "truncated");
}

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

/// The real step, on a file the format 1 writer made.
void
TestVersion1File(const char *path)
{
    std::vector<uint8_t> v1;
    CHECK(LoadFile(path, &v1));
    if (v1.empty())
        return;
    uint32_t version = 0;
    CHECK(PeekFormatVersion(v1.data(), v1.size(), &version));
    CHECK(version == 1);

    Program program;
    std::string error;
    CHECK(ReadExact(v1, &program, &error));
    CHECK(error.empty());
    CHECK(program.formatVersion == kBrainFormatVersion);
    // What version 1 held is there...
    CHECK(program.tickRate == 60 && program.seed == 42);
    CHECK(program.slots.size() == 6 && program.outputs.size() == 4 &&
          program.transitions.size() == 3 && program.taps.size() == 3);
    CHECK(program.transitions[0].mode == BlendMode::Inertialize);
    CHECK(program.outputs[0].kind == OutputKind::LayerDrive &&
          program.outputs[0].label == "CrouchLayer" &&
          program.outputs[0].fadeTicks == 5);
    // ...and every field version 2 added is at its default.
    CHECK(program.manipCommit == ManipCommit::None);
    CHECK(program.manipLayerInput == kNone && !program.manipPauseWhileHeld);
    CHECK(program.innerRate == 0);
    // USD's fallback stage conventions: a version 1 file recorded none.
    CHECK(program.upAxis == UpAxis::Y && program.metersPerUnit == 0.01);
    CHECK(program.inertializers.empty() && program.safeties.empty() &&
          program.bridges.empty());
    for (const TransitionDef &t : program.transitions)
        CHECK(t.inertializers.empty());
    const OutputDef fresh;
    for (const OutputDef &o : program.outputs) {
        CHECK(o.clipTimeInput == kNone && o.clipWeightInput == kNone &&
              o.clipParamInput == kNone && o.clipParamInputY == kNone);
        CHECK(o.clipLength == 0 && o.rate.kind == RefKind::None &&
              o.param.kind == RefKind::None && o.rateValue == fresh.rateValue);
        CHECK(o.loop == LoopMode::Loop && o.syncGroup == kNone &&
              o.syncRole == SyncRole::Auto);
    }

    // Written back it is a version 2 file that reads as the same program,
    // and it is longer by exactly what version 2 added.
    std::vector<uint8_t> v2;
    CHECK(WriteProgram(program, &v2, &error));
    CHECK(PeekFormatVersion(v2.data(), v2.size(), &version) && version == 2);
    Program again;
    CHECK(ReadExact(v2, &again, &error));
    std::string where;
    CHECK(ProgramsEqual(program, again, &where));
    const size_t refBytes = 1 + 4 + (1 + 4 + 16);
    const size_t perOutput = 4 * (4 + 1) + 8 + refBytes + 4 + refBytes + 1 + 4 + 1;
    const size_t perTransition = 4;
    const size_t tail = 1 + 4 + 1 + 8 + 1 + 8 + 3 * 4;
    CHECK(v2.size() == v1.size() + program.outputs.size() * perOutput +
                           program.transitions.size() * perTransition + tail);

    // Without the step the file is refused with a message to recompile.
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(v1.data(), v1.size(), nullptr, 0,
                                              &again, &error));
    CHECK_CONTAINS(error, "no upgrader from format version 1");
    CHECK_CONTAINS(error, "recompile");

    // A version 1 file is refused when truncated at any length or with
    // one byte changed, as a current file is.
    for (size_t n = 0; n < v1.size(); ++n) {
        const std::unique_ptr<uint8_t[]> copy = ExactCopy(v1.data(), n);
        CHECK(!ReadProgram(copy.get(), n, &again, nullptr));
    }
    for (size_t at = 0; at < v1.size(); at += 7) {
        std::vector<uint8_t> bad = v1;
        bad[at] ^= 0x10;
        CHECK(!ReadExact(bad, &again, nullptr));
    }

    // A version 1 payload cut short or followed by bytes, sealed again so
    // that the framing holds: the step itself refuses it.
    std::vector<uint8_t> payload(v1.begin() + internal::kHeaderSize,
                                 v1.end() - internal::kChecksumSize);
    std::vector<uint8_t> image;
    std::vector<uint8_t> longer = payload;
    longer.push_back(0);
    CHECK(internal::WrapPayload(1, longer, &image, nullptr));
    error.clear();
    CHECK(!ReadExact(image, &again, &error));
    CHECK_CONTAINS(error, "from format version 1 to 2 failed");
    CHECK_CONTAINS(error, "unexpected bytes");
    for (size_t n = 0; n < payload.size(); n += 3) {
        std::vector<uint8_t> shorter(payload.begin(), payload.begin() + long(n));
        CHECK(internal::WrapPayload(1, shorter, &image, nullptr));
        error.clear();
        CHECK(!ReadExact(image, &again, &error));
        CHECK_CONTAINS(error, "from format version 1 to 2 failed");
    }

    // A version 2 payload stamped as version 1 does not pass for one.
    std::vector<uint8_t> v2payload(v2.begin() + internal::kHeaderSize,
                                   v2.end() - internal::kChecksumSize);
    CHECK(internal::WrapPayload(1, v2payload, &image, nullptr));
    CHECK(!ReadExact(image, &again, nullptr));
}

} // namespace

int
main(int argc, char **argv)
{
    TestReadThroughUpgrader();
    TestUpgradeChain();
    TestFramingHelpers();
    if (argc == 2)
        TestVersion1File(argv[1]);
    else
        CHECK(!"expected the path of example_v1.brainexec");
    return Finish("brainBinaryUpgradeTest");
}
