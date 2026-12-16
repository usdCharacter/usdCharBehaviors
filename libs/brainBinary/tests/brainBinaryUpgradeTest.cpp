/// The upgrader: the step table is empty while version 1 is the only
/// format, so the mechanism is driven here with test steps through
/// binaryInternal.h.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;
using internal::UpgradeStep;

namespace {

int g_calls = 0;

// A made-up "version 0": the version 1 payload behind a 4-byte tag.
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

    const UpgradeStep steps[] = {{0, StripTag}};
    Program program;
    std::string error;
    g_calls = 0;
    CHECK(internal::ReadProgramWithUpgraders(old.data(), old.size(), steps, 1,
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
    CHECK(!internal::ReadProgramWithUpgraders(untagged.data(), untagged.size(), steps, 1,
                                              &program, &error));
    CHECK_CONTAINS(error, "the OLD! tag is missing");

    // What a step produces is decoded and validated like any payload.
    const UpgradeStep garbage[] = {{0, MakesGarbage}};
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(old.data(), old.size(), garbage, 1,
                                              &program, &error));
    CHECK(!error.empty());
    CHECK(program.slots.empty());

    // The framing is checked before any step runs.
    std::vector<uint8_t> corrupt = old;
    corrupt[corrupt.size() / 2] ^= 1;
    g_calls = 0;
    error.clear();
    CHECK(!internal::ReadProgramWithUpgraders(corrupt.data(), corrupt.size(), steps, 1,
                                              &program, &error));
    CHECK_CONTAINS(error, "checksum");
    CHECK(g_calls == 0);

    // Truncated old files are refused at every length, as current ones.
    for (size_t n = 0; n < old.size(); ++n) {
        const std::unique_ptr<uint8_t[]> copy = ExactCopy(old.data(), n);
        CHECK(!internal::ReadProgramWithUpgraders(copy.get(), n, steps, 1, &program, nullptr));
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

} // namespace

int
main()
{
    TestReadThroughUpgrader();
    TestUpgradeChain();
    TestFramingHelpers();
    return Finish("brainBinaryUpgradeTest");
}
