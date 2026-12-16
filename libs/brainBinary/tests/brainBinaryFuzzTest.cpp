/// A deterministic fuzz of ReadProgram: random byte flips of a valid
/// image, half of them framed again with a correct size and checksum so
/// that the decoder and ValidateProgram see the damage. Nothing may crash
/// or read outside the buffer (run it under ASan/UBSan to see the
/// latter); whatever reads back must be a valid program that writes again.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;

namespace {

struct XorShift {
    uint64_t state;

    uint64_t Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
    size_t Below(size_t n) { return size_t(Next() % n); }
};

struct Tally {
    size_t read = 0, refused = 0;
};

void
ReadMutated(const std::vector<uint8_t> &image, Tally *tally)
{
    const std::unique_ptr<uint8_t[]> copy = ExactCopy(image.data(), image.size());
    Program program;
    std::string error;
    if (!ReadProgram(copy.get(), image.size(), &program, &error)) {
        CHECK(!error.empty());
        ++tally->refused;
        return;
    }
    ++tally->read;
    // What was accepted is a valid program, and writing it gives back the
    // very bytes it was read from: there is one encoding per program.
    CHECK(ValidateProgram(program, nullptr));
    std::vector<uint8_t> again;
    CHECK(WriteProgram(program, &again, &error));
    CHECK(again == image);
}

} // namespace

int
main()
{
    std::vector<uint8_t> image;
    CHECK(WriteProgram(BuildRichProgram(), &image, nullptr));
    const size_t payloadEnd = image.size() - internal::kChecksumSize;

    XorShift rng{0x9e3779b97f4a7c15ull};
    Tally raw, sealed;
    const int iterations = 6000;
    for (int it = 0; it < iterations; ++it) {
        std::vector<uint8_t> bad = image;
        const bool seal = it % 2 == 1;
        // Sealed runs keep the header intact so the damage reaches the
        // decoder; raw runs may hit anything, the header included.
        const size_t first = seal ? internal::kHeaderSize : 0;
        const size_t span = (seal ? payloadEnd : bad.size()) - first;
        const size_t flips = 1 + rng.Below(4);
        for (size_t k = 0; k < flips; ++k) {
            const size_t at = first + rng.Below(span);
            switch (rng.Below(4)) {
            case 0: bad[at] ^= uint8_t(1u << rng.Below(8)); break;
            case 1: bad[at] = uint8_t(rng.Next()); break;
            case 2: bad[at] = 0xff; break;
            default: bad[at] = 0; break;
            }
        }
        // Now and then change the length as well.
        if (it % 16 == 3)
            bad.resize(internal::kMinImageSize + rng.Below(bad.size() - internal::kMinImageSize));
        else if (it % 16 == 7)
            bad.insert(bad.begin() + internal::kHeaderSize + rng.Below(span - internal::kHeaderSize),
                       1 + rng.Below(8), uint8_t(rng.Next()));
        if (seal)
            CHECK(internal::SealImage(&bad));
        ReadMutated(bad, seal ? &sealed : &raw);
    }

    // Unsealed damage is caught by the framing (the rare flip that leaves
    // the bytes unchanged reads back). Sealed damage gets past it: some
    // lands in a label or a float and reads, the rest must be refused by
    // the decoder or the validator.
    CHECK(raw.read + raw.refused == size_t(iterations) / 2);
    CHECK(raw.refused > raw.read);
    CHECK(sealed.read + sealed.refused == size_t(iterations) / 2);
    CHECK(sealed.read > 0);
    CHECK(sealed.refused > 0);
    std::printf("raw: %zu read, %zu refused; sealed: %zu read, %zu refused\n",
                raw.read, raw.refused, sealed.read, sealed.refused);

    // Pure noise behind a valid frame.
    for (int it = 0; it < 2000; ++it) {
        std::vector<uint8_t> payload(rng.Below(300));
        for (uint8_t &b : payload)
            b = uint8_t(rng.Next() >> 32);
        std::vector<uint8_t> noise;
        CHECK(internal::WrapPayload(kBrainFormatVersion, payload, &noise, nullptr));
        Tally tally;
        ReadMutated(noise, &tally);
    }
    return Finish("brainBinaryFuzzTest");
}
