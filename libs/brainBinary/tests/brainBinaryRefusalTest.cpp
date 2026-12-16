/// Everything ReadProgram must refuse: truncated, foreign, mis-sized,
/// corrupted, too new, and well-formed but invalid images.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;

static std::vector<uint8_t>
RichImage()
{
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(BuildRichProgram(), &bytes, nullptr));
    return bytes;
}

static void
PutU32(std::vector<uint8_t> &bytes, size_t at, uint32_t v)
{
    for (int k = 0; k < 4; ++k)
        bytes[at + k] = uint8_t(v >> (8 * k));
}

/// Expects a refusal whose reason contains \p part, and \p program left
/// untouched.
static void
ExpectRefused(const std::vector<uint8_t> &image, const char *part, int line)
{
    Program program;
    program.seed = 0x5eed;
    std::string error;
    const bool read = ReadExact(image, &program, &error);
    if (read || error.find(part) == std::string::npos || program.seed != 0x5eed ||
        !program.slots.empty()) {
        std::fprintf(stderr, "line %d: expected a refusal containing \"%s\", got %s \"%s\"\n",
                     line, part, read ? "success" : "refusal", error.c_str());
        ++g_failures;
    }
    // The same call with no error string must refuse as well.
    Program quiet;
    CHECK(!ReadExact(image, &quiet, nullptr));
}
#define EXPECT_REFUSED(image, part) ExpectRefused(image, part, __LINE__)

static void
TestTruncation()
{
    const std::vector<uint8_t> image = RichImage();
    // Every strict prefix of the file, as is.
    for (size_t n = 0; n < image.size(); ++n) {
        const std::unique_ptr<uint8_t[]> copy = ExactCopy(image.data(), n);
        Program program;
        std::string error;
        const bool read = ReadProgram(copy.get(), n, &program, &error);
        CHECK(!read);
        CHECK(!error.empty());
        if (read || error.empty()) {
            std::fprintf(stderr, "prefix of %zu bytes\n", n);
            return;
        }
    }
    // Every strict prefix of the payload, framed again with a correct
    // size and checksum, so that the decoder itself meets the early end.
    const std::vector<uint8_t> payload(image.begin() + internal::kHeaderSize,
                                       image.end() - internal::kChecksumSize);
    for (size_t n = 0; n < payload.size(); ++n) {
        std::vector<uint8_t> cut;
        CHECK(internal::WrapPayload(kBrainFormatVersion,
                                    std::vector<uint8_t>(payload.begin(), payload.begin() + n),
                                    &cut, nullptr));
        Program program;
        std::string error;
        const bool read = ReadExact(cut, &program, &error);
        CHECK(!read);
        CHECK(!error.empty());
        if (read || error.empty()) {
            std::fprintf(stderr, "payload prefix of %zu bytes\n", n);
            return;
        }
    }
    // The whole payload framed again is the original file.
    std::vector<uint8_t> whole;
    CHECK(internal::WrapPayload(kBrainFormatVersion, payload, &whole, nullptr));
    CHECK(whole == image);

    EXPECT_REFUSED(std::vector<uint8_t>(image.begin(), image.begin() + 5), "truncated");
    EXPECT_REFUSED(std::vector<uint8_t>(image.begin(), image.begin() + 23), "truncated");
    EXPECT_REFUSED(std::vector<uint8_t>(image.begin(), image.end() - 1), "size field");
}

static void
TestFraming()
{
    const std::vector<uint8_t> image = RichImage();
    std::string error;
    Program program;

    CHECK(!ReadProgram(nullptr, 0, &program, &error));
    CHECK(!error.empty());
    CHECK(!ReadProgram(nullptr, 100, &program, nullptr));
    CHECK(!ReadProgram(image.data(), image.size(), nullptr, &error));
    CHECK(!ReadProgram(image.data(), image.size(), nullptr, nullptr));

    // Foreign magic: a .rigexec-like file, and one flipped magic byte.
    std::vector<uint8_t> bad = image;
    std::memcpy(bad.data(), "RIGEXEC\0", 8);
    EXPECT_REFUSED(bad, "magic");
    for (size_t k = 0; k < internal::kMagicSize; ++k) {
        bad = image;
        bad[k] ^= 0x20;
        EXPECT_REFUSED(bad, "magic");
    }
    EXPECT_REFUSED(std::vector<uint8_t>(64, 0), "magic");
    const char text[] = "#usda 1.0\n(\n    defaultPrim = \"Brain\"\n)\n";
    EXPECT_REFUSED(std::vector<uint8_t>(text, text + sizeof(text)), "magic");

    // Size field one too small, one too large, and a padded buffer.
    bad = image;
    PutU32(bad, internal::kSizeOffset, uint32_t(image.size() - 1));
    EXPECT_REFUSED(bad, "size field");
    bad = image;
    PutU32(bad, internal::kSizeOffset, uint32_t(image.size() + 1));
    EXPECT_REFUSED(bad, "size field");
    bad = image;
    PutU32(bad, internal::kSizeOffset, 0xffffffffu);
    EXPECT_REFUSED(bad, "size field");
    bad = image;
    bad.push_back(0);
    EXPECT_REFUSED(bad, "size field");

    // A flipped bit in each checksum byte, and in the payload.
    for (size_t k = 1; k <= internal::kChecksumSize; ++k) {
        bad = image;
        bad[bad.size() - k] ^= 0x01;
        EXPECT_REFUSED(bad, "checksum");
    }
    bad = image;
    bad[internal::kV1SeedOffset] ^= 0x80;
    EXPECT_REFUSED(bad, "checksum");
    bad = image;
    bad[bad.size() / 2] ^= 0x04;
    EXPECT_REFUSED(bad, "checksum");

    // Payload bytes after the program, framed correctly.
    bad = image;
    bad.insert(bad.end() - internal::kChecksumSize, 3, 0);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "unexpected bytes follow");
}

static void
TestVersions()
{
    const std::vector<uint8_t> image = RichImage();
    const std::string current = std::to_string(kBrainFormatVersion);

    // One version newer, with the stale checksum and with a correct one.
    std::vector<uint8_t> newer = image;
    PutU32(newer, internal::kVersionOffset, kBrainFormatVersion + 1);
    for (int sealed = 0; sealed < 2; ++sealed) {
        if (sealed)
            CHECK(internal::SealImage(&newer));
        Program program;
        std::string error;
        CHECK(!ReadExact(newer, &program, &error));
        CHECK_CONTAINS(error, ("version " + std::to_string(kBrainFormatVersion + 1)).c_str());
        CHECK_CONTAINS(error, ("up to version " + current).c_str());
        CHECK_CONTAINS(error, "recompile with a newer usdBrain");
    }
    newer = image;
    PutU32(newer, internal::kVersionOffset, 0xffffffffu);
    CHECK(internal::SealImage(&newer));
    EXPECT_REFUSED(newer, "4294967295");

    // Version 0 never existed: no upgrader knows it.
    std::vector<uint8_t> older = image;
    PutU32(older, internal::kVersionOffset, 0);
    CHECK(internal::SealImage(&older));
    EXPECT_REFUSED(older, "no upgrader from format version 0");
}

static void
TestCounts()
{
    const std::vector<uint8_t> image = RichImage();
    const uint32_t slotCount = uint32_t(BuildRichProgram().slots.size());

    const uint32_t hostile[] = {0xffffffffu, 0x80000000u, 0x7fffffffu, 0x01000000u,
                                uint32_t(image.size()), slotCount + 1, slotCount - 1, 0};
    for (uint32_t count : hostile) {
        std::vector<uint8_t> bad = image;
        PutU32(bad, internal::kV1SlotCountOffset, count);
        CHECK(internal::SealImage(&bad));
        Program program;
        std::string error;
        CHECK(!ReadExact(bad, &program, &error));
        CHECK(!error.empty());
    }
    std::vector<uint8_t> bad = image;
    PutU32(bad, internal::kV1SlotCountOffset, 0xffffffffu);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "the slot table count 4294967295");
    EXPECT_REFUSED(bad, "cannot fit");

    // The first slot's label length, 23 bytes into the slot.
    const size_t labelLength = internal::kV1SlotCountOffset + 4 + 23;
    bad = image;
    PutU32(bad, labelLength, 0xfffffff0u);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a slot label count 4294967280");

    // A huge value at every 4-byte position of the payload: whichever
    // field it lands in, the read returns and allocates nothing absurd.
    // Positions that hold no count or index (the seed, a float) may
    // still read back successfully.
    const size_t end = image.size() - internal::kChecksumSize - 4;
    size_t refused = 0, total = 0;
    for (uint32_t value : {0xffffffffu, 0x7fffffffu, 0x00ffffffu}) {
        for (size_t at = internal::kHeaderSize; at <= end; ++at) {
            bad = image;
            PutU32(bad, at, value);
            CHECK(internal::SealImage(&bad));
            Program program;
            std::string error;
            const bool read = ReadExact(bad, &program, &error);
            CHECK(read || !error.empty());
            refused += !read;
            ++total;
        }
    }
    CHECK(refused > 0);
    CHECK(refused < total);
}

static void
TestEnumsAndFlags()
{
    const std::vector<uint8_t> image = RichImage();
    const size_t slot0 = internal::kV1SlotCountOffset + 4;

    // First slot's type, the type of its initial value, its merge rule.
    std::vector<uint8_t> bad = image;
    bad[slot0] = kValueTypeCount;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a slot type at payload byte 52 is 7, out of range");
    bad = image;
    bad[slot0] = 0xff;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "out of range");
    bad = image;
    bad[slot0 + 1] = 200;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a value type");
    bad = image;
    bad[slot0 + 22] = 4;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a slot merge rule");

    // A flag byte that is neither 0 nor 1: the first source's `enabled`.
    // Find the source table by decoding nothing: it follows the slots, so
    // search for the first source's label and step back over the fields.
    const std::string label = "source0";
    size_t labelAt = 0;
    for (size_t k = 0; k + label.size() <= image.size(); ++k)
        if (std::memcmp(image.data() + k, label.data(), label.size()) == 0) {
            labelAt = k;
            break;
        }
    CHECK(labelAt != 0);
    const size_t enabledAt = labelAt - 4 - 2;
    CHECK(image[enabledAt] == 0 && image[enabledAt + 1] == 1);
    bad = image;
    bad[enabledAt] = 2;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a source enabled flag");
    bad = image;
    bad[enabledAt - 1] = 3; // arbitration has 3 values
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "a source arbitration");

    // Every single byte set to 0xff, one at a time, framed correctly:
    // each either reads or is refused with a reason.
    size_t refused = 0;
    for (size_t at = internal::kHeaderSize; at < image.size() - internal::kChecksumSize; ++at) {
        bad = image;
        if (bad[at] == 0xff)
            continue;
        bad[at] = 0xff;
        CHECK(internal::SealImage(&bad));
        Program program;
        std::string error;
        const bool read = ReadExact(bad, &program, &error);
        CHECK(read || !error.empty());
        refused += !read;
    }
    CHECK(refused > 0);
}

static void
TestInvalidProgram()
{
    const std::vector<uint8_t> image = RichImage();

    // Decodes, but the entry machine index is outside the machine table.
    std::vector<uint8_t> bad = image;
    PutU32(bad, internal::kV1EntryMachineOffset, 77);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "invalid program");
    EXPECT_REFUSED(bad, "entry machine index 77");

    // The manip held slot must be a bool slot; slot 1 is a float.
    bad = image;
    PutU32(bad, internal::kV1ManipHeldSlotOffset, 1);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "manip held slot must be bool");

    // A tick rate of zero.
    bad = image;
    for (size_t k = 0; k < 8; ++k)
        bad[internal::kV1TickRateOffset + k] = 0;
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "tick rate");

    // A slot whose type disagrees with its initial value: both bytes are
    // valid value types, so only ValidateProgram can object.
    bad = image;
    bad[internal::kV1SlotCountOffset + 4] = uint8_t(ValueType::Int);
    CHECK(internal::SealImage(&bad));
    EXPECT_REFUSED(bad, "invalid program");

    // The untouched image still reads.
    Program program;
    std::string error;
    CHECK(ReadExact(image, &program, &error));
    CHECK(error.empty());
}

/// What ValidateProgram holds about rig writes, so neither the writer,
/// the reader nor Brain::Create passes a program the runtime could not
/// carry out as authored. Outputs of the rich program: 0 a Float3 binding
/// on input 7 (vec3f), 1 a layer drive on input 8 (float), 3 a locomotion
/// with root input 4 (vec3d), 4 a Quatf binding on input 1 (matrix4d).
static void
TestRigWriteRules()
{
    const Program rich = BuildRichProgram();
    std::string error;
    CHECK(ValidateProgram(rich, &error));

    const auto refused = [&rich](void (*edit)(Program &), const char *part,
                                 int line) {
        Program p = rich;
        edit(p);
        std::string why;
        const bool valid = ValidateProgram(p, &why);
        if (valid || why.find(part) == std::string::npos) {
            std::fprintf(stderr, "%s:%d: expected a refusal naming \"%s\", got "
                                 "valid=%d \"%s\"\n",
                         __FILE__, line, part, int(valid), why.c_str());
            ++g_failures;
        }
        std::vector<uint8_t> bytes;
        CHECK(!WriteProgram(p, &bytes, nullptr));
    };
    const auto accepted = [&rich](void (*edit)(Program &), int line) {
        Program p = rich;
        edit(p);
        std::string why;
        if (!ValidateProgram(p, &why)) {
            std::fprintf(stderr, "%s:%d: refused: %s\n", __FILE__, line,
                         why.c_str());
            ++g_failures;
            return;
        }
        // And it survives the file.
        std::vector<uint8_t> bytes;
        Program back;
        CHECK(WriteProgram(p, &bytes, nullptr));
        CHECK(ReadProgram(bytes.data(), bytes.size(), &back, nullptr));
    };

    // A binding's source must fit its host kind.
    refused([](Program &p) { p.outputs[0].hostKind = 0; },
            "'hand' source is float3, which cannot be written", __LINE__);
    refused([](Program &p) { p.outputs[4].hostKind = 6; },
            "'head' source is quatf", __LINE__);
    refused([](Program &p) { p.outputs[0].hostKind = 200; }, "unknown (200)",
            __LINE__);
    accepted([](Program &p) { p.outputs[0].hostKind = 4; }, __LINE__);
    // A layer drive writes a scalar weight.
    refused([](Program &p) { p.outputs[1].hostKind = 3; },
            "'additive' drives a rig input of kind int (3)", __LINE__);
    accepted([](Program &p) { p.outputs[1].hostKind = 0; }, __LINE__);
    // A locomotion root takes a velocity.
    refused([](Program &p) { p.outputs[3].rootHostKind = 0; },
            "'walker' root input is of kind double (0)", __LINE__);
    refused([](Program &p) { p.outputs[3].rootHostKind = 17; },
            "must be vec3d, vec3f or matrix4d", __LINE__);
    accepted([](Program &p) { p.outputs[3].rootHostKind = 7; }, __LINE__);
    accepted([](Program &p) { p.outputs[3].rootHostKind = 4; }, __LINE__);
    // With no root input the kind is not looked at.
    accepted([](Program &p) {
                 p.outputs[3].rootInput = kNone;
                 p.outputs[3].rootHostKind = 2;
             },
             __LINE__);

    // Outputs sharing an input: one output kind,
    refused([](Program &p) { p.outputs[1].rigInput = 7; },
            "outputs 'hand' and 'additive' share rig input 7 but are of "
            "different output kinds",
            __LINE__);
    refused([](Program &p) { p.outputs[3].rootInput = 1; },
            "outputs 'walker' and 'head' share rig input 1 but are of "
            "different output kinds",
            __LINE__);
    refused([](Program &p) { p.outputs[3].rootInput = 8; },
            "'additive' and 'walker' share rig input 8", __LINE__);
    // one host kind,
    refused([](Program &p) {
                OutputDef twin = p.outputs[0];
                twin.label = "hand2";
                twin.always = true;
                twin.hostKind = 6;
                p.outputs.push_back(twin);
            },
            "outputs 'hand' and 'hand2' share rig input 7 but disagree on its "
            "kind: vec3f (7) and vec3d (6)",
            __LINE__);
    refused([](Program &p) {
                OutputDef twin = p.outputs[1];
                twin.label = "additive2";
                twin.always = true;
                twin.hostKind = 0;
                p.outputs.push_back(twin);
            },
            "'additive' and 'additive2' share rig input 8 but disagree",
            __LINE__);
    // and, for bindings, one value type.
    refused([](Program &p) {
                p.outputs[0].hostKind = 4;
                p.outputs[0].rigInput = 1;
            },
            "outputs 'hand' and 'head' share rig input 1 but their sources "
            "are float3 and quatf, which cannot blend",
            __LINE__);
    // Bindings of one type and kind, and several layer drives, may share.
    accepted([](Program &p) {
                 OutputDef twin = p.outputs[0];
                 twin.label = "hand2";
                 twin.always = true;
                 twin.source = Ref();
                 twin.source.kind = RefKind::Const;
                 twin.source.constant = Value::Float3(1, 2, 3);
                 p.outputs.push_back(twin);
                 twin = p.outputs[1];
                 twin.label = "additive2";
                 twin.always = true;
                 p.outputs.push_back(twin);
             },
             __LINE__);
    // Fields another kind owns share nothing: the event and the
    // locomotions of the rich program carry rigInput 7 too.
    CHECK(rich.outputs[2].rigInput == 7 && rich.outputs[3].rigInput == 7);
}

int
main()
{
    TestTruncation();
    TestFraming();
    TestVersions();
    TestCounts();
    TestEnumsAndFlags();
    TestInvalidProgram();
    TestRigWriteRules();
    return Finish("brainBinaryRefusalTest");
}
