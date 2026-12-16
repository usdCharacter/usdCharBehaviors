/// Round trip, determinism and PeekFormatVersion of the .brainexec writer
/// and reader, and what WriteProgram refuses.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;

static void
TestRichRoundTrip()
{
    const Program rich = BuildRichProgram();
    std::string error;
    CHECK(ValidateProgram(rich, &error));
    CHECK(error.empty());

    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(rich, &bytes, &error));
    CHECK(error.empty());
    CHECK(bytes.size() > internal::kMinImageSize);
    CHECK(std::memcmp(bytes.data(), "BRAINEXE", 8) == 0);

    Program back;
    CHECK(ReadExact(bytes, &back, &error));
    CHECK(error.empty());
    std::string where;
    CHECK(ProgramsEqual(rich, back, &where));
    if (!where.empty())
        std::fprintf(stderr, "first difference: %s\n", where.c_str());

    std::vector<uint8_t> again;
    CHECK(WriteProgram(back, &again, &error));
    CHECK(again == bytes);

    // Null error pointers are accepted on success.
    Program quiet;
    std::vector<uint8_t> quietBytes;
    CHECK(WriteProgram(rich, &quietBytes, nullptr));
    CHECK(ReadProgram(quietBytes.data(), quietBytes.size(), &quiet, nullptr));
    CHECK(ProgramsEqual(rich, quiet));
}

static void
TestComparisonNoticesDifferences()
{
    // The comparison is what the round trip rests on, so it must see a
    // change in a deep field and in a float's bit pattern.
    const Program rich = BuildRichProgram();
    std::string where;
    Program other = rich;
    other.outputs[3].move.constant.f[1] += 1;
    CHECK(!ProgramsEqual(rich, other, &where));
    CHECK_CONTAINS(where, "outputs[3].move.constant.f[1]");
    other = rich;
    other.slots[3].initial.f[0] = 0.0f; // was -0
    CHECK(!ProgramsEqual(rich, other, &where));
    other = rich;
    other.sensors[0].filterTags[2] = "lo";
    CHECK(!ProgramsEqual(rich, other, &where));
    CHECK_CONTAINS(where, "sensors[0].filterTags");

    // And every such change must change the bytes.
    std::vector<uint8_t> a, b;
    CHECK(WriteProgram(rich, &a, nullptr));
    CHECK(WriteProgram(other, &b, nullptr));
    CHECK(a != b);
}

static void
TestDefaultRoundTrip()
{
    const Program empty;
    std::string error;
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(empty, &bytes, &error));
    // Header, the fixed fields, fourteen empty tables, the format 2 tail
    // (manip commit, layer input, pause flag, inner rate, up axis,
    // metersPerUnit, three empty tables), checksum.
    CHECK(bytes.size() == internal::kV1SlotCountOffset + 14 * 4 +
                              (1 + 4 + 1 + 8 + 1 + 8 + 3 * 4) +
                              internal::kChecksumSize);
    Program back = BuildRichProgram();
    CHECK(ReadExact(bytes, &back, &error));
    CHECK(ProgramsEqual(empty, back));
}

static void
TestDeterminism()
{
    std::vector<uint8_t> a, b, c;
    CHECK(WriteProgram(BuildRichProgram(), &a, nullptr));
    CHECK(WriteProgram(BuildRichProgram(), &b, nullptr));
    CHECK(a == b);
    // The output vector's previous contents do not leak into the result.
    c.assign(5000, 0xab);
    CHECK(WriteProgram(BuildRichProgram(), &c, nullptr));
    CHECK(a == c);
}

static void
TestLayout()
{
    // Spot checks of the documented layout, byte by byte.
    const Program rich = BuildRichProgram();
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(rich, &bytes, nullptr));
    const uint8_t *b = bytes.data();
    auto u32 = [b](size_t at) {
        return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 |
               uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
    };
    auto u64 = [&u32](size_t at) { return uint64_t(u32(at)) | uint64_t(u32(at + 4)) << 32; };
    CHECK(u32(internal::kVersionOffset) == kBrainFormatVersion);
    CHECK(u32(internal::kSizeOffset) == bytes.size());
    uint64_t rateBits;
    std::memcpy(&rateBits, &rich.tickRate, 8);
    CHECK(u64(internal::kV1TickRateOffset) == rateBits);
    CHECK(u64(internal::kV1SeedOffset) == rich.seed);
    CHECK(b[internal::kV1SeedOffset] == 0x0d); // least significant byte first
    CHECK(u32(internal::kV1RigexecFormatVersionOffset) == 7);
    CHECK(u32(internal::kV1RegistryAbiVersionOffset) == 12);
    CHECK(u64(internal::kV1TableHashOffset) == rich.rig.tableHash);
    CHECK(u32(internal::kV1EntryMachineOffset) == 0);
    CHECK(u32(internal::kV1ManipReleaseBlendTicksOffset) == 18);
    CHECK(u32(internal::kV1ManipHeldSlotOffset) == 0);
    CHECK(u32(internal::kV1OpStateWordsOffset) == 5);
    CHECK(u32(internal::kV1SlotCountOffset) == rich.slots.size());
    // First slot: type bool, then its initial value (type, i, 4 floats).
    const size_t slot0 = internal::kV1SlotCountOffset + 4;
    CHECK(b[slot0] == uint8_t(ValueType::Bool));
    CHECK(b[slot0 + 1] == uint8_t(ValueType::Bool));
    CHECK(u32(slot0 + 2) == 1);
    for (size_t k = 0; k < 16; ++k)
        CHECK(b[slot0 + 6 + k] == 0);
    CHECK(b[slot0 + 22] == uint8_t(MergeRule::Or));
    CHECK(u32(slot0 + 23) == 4);
    CHECK(std::memcmp(b + slot0 + 27, "held", 4) == 0);
    const size_t body = bytes.size() - internal::kChecksumSize;
    CHECK(u64(body) == internal::Fnv1a64(b, body));
    // FNV-1a 64 reference values.
    CHECK(internal::Fnv1a64(b, 0) == 0xcbf29ce484222325ull);
    const uint8_t a = 'a';
    CHECK(internal::Fnv1a64(&a, 1) == 0xaf63dc4c8601ec8cull);
}

static void
TestPeek()
{
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(BuildRichProgram(), &bytes, nullptr));
    uint32_t version = 99;
    CHECK(PeekFormatVersion(bytes.data(), bytes.size(), &version));
    CHECK(version == kBrainFormatVersion);
    // Twelve bytes are enough; eleven are not.
    version = 99;
    CHECK(PeekFormatVersion(ExactCopy(bytes.data(), 12).get(), 12, &version));
    CHECK(version == kBrainFormatVersion);
    version = 99;
    for (size_t n = 0; n < 12; ++n)
        CHECK(!PeekFormatVersion(ExactCopy(bytes.data(), n).get(), n, &version));
    CHECK(version == 99);
    // It reports a version this code cannot read, so a caller can say so.
    bytes[internal::kVersionOffset] = 0x34;
    bytes[internal::kVersionOffset + 1] = 0x12;
    CHECK(PeekFormatVersion(bytes.data(), bytes.size(), &version));
    CHECK(version == 0x1234);
    bytes[0] = 'b';
    CHECK(!PeekFormatVersion(bytes.data(), bytes.size(), &version));
    CHECK(!PeekFormatVersion(nullptr, 0, &version));
    CHECK(!PeekFormatVersion(nullptr, 64, &version));
    bytes[0] = 'B';
    CHECK(!PeekFormatVersion(bytes.data(), bytes.size(), nullptr));
}

static void
TestWriteRefusals()
{
    std::string error;
    std::vector<uint8_t> bytes = {1, 2, 3};

    CHECK(!WriteProgram(BuildRichProgram(), nullptr, &error));
    CHECK(!error.empty());
    CHECK(!WriteProgram(BuildRichProgram(), nullptr, nullptr));

    // A program ValidateProgram refuses is not written.
    Program bad = BuildRichProgram();
    bad.entryMachine = 77;
    error.clear();
    CHECK(!WriteProgram(bad, &bytes, &error));
    CHECK_CONTAINS(error, "entry machine");
    CHECK(bytes.empty());

    bad = BuildRichProgram();
    bad.formatVersion = kBrainFormatVersion + 1;
    CHECK(!WriteProgram(bad, &bytes, &error));
    CHECK_CONTAINS(error, "format version");

    // An enum outside its range, in a field ValidateProgram does not
    // look at, is refused by the writer itself.
    bad = BuildRichProgram();
    bad.slots[2].merge = MergeRule(9);
    error.clear();
    CHECK(!WriteProgram(bad, &bytes, &error));
    CHECK_CONTAINS(error, "merge rule 9 is out of range");
    CHECK(bytes.empty());

    bad = BuildRichProgram();
    bad.ops[0].inputs[2].constant.type = ValueType(kValueTypeCount);
    CHECK(!WriteProgram(bad, &bytes, &error));
    CHECK_CONTAINS(error, "out of range");
}

int
main()
{
    TestRichRoundTrip();
    TestComparisonNoticesDifferences();
    TestDefaultRoundTrip();
    TestDeterminism();
    TestLayout();
    TestPeek();
    TestWriteRefusals();
    return Finish("brainBinaryRoundTripTest");
}
