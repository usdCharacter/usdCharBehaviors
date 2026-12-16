/// Hostile input: a trace cut at every length, and fixed-seed bit flips,
/// with the checksums left as they are and with every checksum re-sealed
/// over the damage so the decoder itself is reached. Nothing may crash or
/// allocate without bound; a cut trace reads as a prefix of the whole one.
/// Meant to run under AddressSanitizer and UndefinedBehaviorSanitizer.

#include "traceTestUtil.h"

#include "brainTrace/codec.h"

using namespace traceTest;

namespace {

/// Where the checksums of a well-formed file are.
struct Layout {
    size_t headerSize = 0;
    std::vector<std::pair<size_t, size_t>> chunks; // offset, size
    size_t index = 0, indexSize = 0, trailer = 0;
};

Layout
LayoutOf(const std::vector<uint8_t> &bytes)
{
    Layout l;
    TraceHeader header;
    std::string error;
    CHECK(traceCodec::DecodeHeader(bytes.data(), bytes.size(), &header, &l.headerSize,
                                   &error));
    size_t at = l.headerSize;
    while (std::memcmp(bytes.data() + at, "FRMS", 4) == 0) {
        traceCodec::ByteReader in(bytes.data() + at + 4, 4);
        const size_t size = traceCodec::kChunkHeaderSize + in.U32() + 8;
        l.chunks.push_back({at, size});
        at += size;
    }
    l.index = at;
    l.trailer = bytes.size() - traceCodec::kTrailerSize;
    l.indexSize = l.trailer - l.index;
    return l;
}

void
Seal(std::vector<uint8_t> *bytes, size_t at, size_t size)
{
    const uint64_t sum = TraceFnv1a64(bytes->data() + at, size - 8);
    for (int k = 0; k < 8; ++k)
        (*bytes)[at + size - 8 + size_t(k)] = uint8_t(sum >> (8 * k));
}

/// Recomputes every checksum where the well-formed file had one.
void
Reseal(std::vector<uint8_t> *bytes, const Layout &l)
{
    Seal(bytes, 0, l.headerSize);
    for (const auto &c : l.chunks)
        Seal(bytes, c.first, c.second);
    Seal(bytes, l.index, l.indexSize);
    Seal(bytes, l.trailer, traceCodec::kTrailerSize);
}

/// Opens \p bytes and, when it opens, calls everything that reads it.
size_t
Exercise(const std::vector<uint8_t> &bytes, const std::shared_ptr<const Program> &program,
         bool verify)
{
    std::string error;
    {
        // The embedded program, when there is one, read from the damage.
        TraceReader blind;
        if (blind.Open(bytes, nullptr, &error) && blind.GetFrameCount()) {
            TraceState s;
            CHECK(blind.Seek(blind.GetLastTick(), &s));
        }
    }
    TraceReader reader;
    if (!reader.Open(bytes, program, &error, true))
        return 0;
    TraceState state;
    bool ok = reader.GetFrameCount() && reader.Seek(reader.GetFirstTick(), &state);
    while (ok)
        ok = reader.Step(&state);
    for (size_t k = 0; k < reader.GetFrameCount(); k += 3) {
        TraceFrame frame;
        CHECK(reader.GetFrame(k, &frame));
        CHECK(reader.Seek(reader.GetFrameTick(k), &state));
        for (const HostCall &c : frame.hostCalls)
            (void)FormatHostCall(c);
        for (const InputEvent &e : frame.inputs)
            (void)FormatInputEvent(e);
    }
    uint64_t changed = 0;
    reader.LastSlotChange(0, reader.GetLastTick(), &changed);
    reader.FindStateEntries(0, 1);
    reader.ListEvents(0, reader.GetLastTick());
    if (verify && reader.GetFrameCount()) {
        (void)VerifyTrace(reader, program);
        TraceHost host(nullptr);
        std::unique_ptr<Brain> brain = Brain::Create(program, &host, &error);
        (void)reader.Resume(reader.GetLastTick(), brain.get(), &host, &error);
    }
    return reader.GetFrameCount() + 1;
}

void
TestTruncation(const std::vector<uint8_t> &bytes, const std::shared_ptr<const Program> &program)
{
    TraceReader whole = OpenOrDie(bytes, program);
    std::string error;
    size_t opened = 0;
    for (size_t n = 0; n <= bytes.size(); ++n) {
        const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + long(n));
        TraceReader reader;
        if (!reader.Open(cut, program, &error))
            continue;
        ++opened;
        CHECK(reader.GetFrameCount() <= whole.GetFrameCount());
        CHECK(n == bytes.size() || reader.IsTruncated());
        // A prefix of the whole trace.
        if (n % 61 == 0 || n == bytes.size()) {
            for (size_t k = 0; k < reader.GetFrameCount(); ++k) {
                TraceState a, b;
                CHECK(reader.Seek(reader.GetFrameTick(k), &a));
                CHECK(whole.Seek(reader.GetFrameTick(k), &b));
                CHECK(SameState(a, b));
            }
            CHECK(VerifyTrace(reader, program).ok);
        }
    }
    CHECK(opened > bytes.size() / 2);
}

void
TestFlips(const std::vector<uint8_t> &bytes, const std::shared_ptr<const Program> &program,
          uint64_t seed, int rounds)
{
    const Layout layout = LayoutOf(bytes);
    Rng rng(seed);
    size_t opened = 0, resealedOpened = 0;
    for (int round = 0; round < rounds; ++round) {
        std::vector<uint8_t> damaged = bytes;
        const int flips = 1 + int(rng.Next() % 3);
        for (int k = 0; k < flips; ++k) {
            const size_t at = size_t(rng.Next() % damaged.size());
            if (rng.Next() % 4 == 0)
                damaged[at] = uint8_t(rng.Next()); // a whole byte
            else
                damaged[at] ^= uint8_t(1u << (rng.Next() % 8));
        }
        opened += Exercise(damaged, program, round % 8 == 0) != 0;
        Reseal(&damaged, layout);
        resealedOpened += Exercise(damaged, program, round % 4 == 0) != 0;
    }
    std::printf("flips: %zu of %d damaged files opened, %zu re-sealed ones\n", opened,
                rounds, resealedOpened);

    // Counts as large as they get, re-sealed: refused before allocating.
    TraceReader whole = OpenOrDie(bytes, program);
    for (size_t at = layout.chunks[0].first + traceCodec::kChunkHeaderSize;
         at + 4 <= layout.chunks[0].first + layout.chunks[0].second - 8; ++at) {
        std::vector<uint8_t> huge = bytes;
        for (int k = 0; k < 4; ++k)
            huge[at + size_t(k)] = 0xff;
        Reseal(&huge, layout);
        Exercise(huge, program, false);
    }
}

/// A header whose table sizes disagree with the program its content hash
/// names (re-sealed, so only the sizes lie): Open refuses it, so nothing
/// indexes the program's tables with the header's sizes.
void
TestForgedSizes(const std::vector<uint8_t> &bytes,
                const std::shared_ptr<const Program> &program, bool embedded)
{
    const Layout layout = LayoutOf(bytes);
    // slotCount .. outputCount: nine u32 from byte 48.
    for (size_t field = 0; field < 9; ++field) {
        for (const uint32_t delta : {1u, 7u, 0xffffffffu}) {
            std::vector<uint8_t> forged = bytes;
            const size_t at = 48 + 4 * field;
            traceCodec::ByteReader in(forged.data() + at, 4);
            const uint32_t v = in.U32() + delta;
            for (int k = 0; k < 4; ++k)
                forged[at + size_t(k)] = uint8_t(v >> (8 * k));
            Reseal(&forged, layout);
            std::string error;
            TraceReader reader;
            CHECK(!reader.Open(forged, program, &error, true));
            TraceReader blind;
            CHECK(!embedded || !blind.Open(forged, nullptr, &error));
            Exercise(forged, program, true);
        }
    }
}

} // namespace

int
main()
{
    for (const bool embed : {false, true}) {
        RunOptions o;
        o.ticks = 20;
        o.trace.keyframeInterval = 6;
        o.trace.embedProgram = embed;
        Run run;
        CHECK(run.Go(o));
        std::printf("trace of %zu bytes%s\n", run.stream.bytes.size(),
                    embed ? ", program embedded" : "");
        TestTruncation(run.stream.bytes, run.program);
        TestFlips(run.stream.bytes, run.program, embed ? 0x5eed : 0xf00d, 2000);
        TestForgedSizes(run.stream.bytes, run.program, embed);
    }
    return Finish("brainTraceFuzz");
}
