#ifndef BRAIN_BINARY_BINARY_INTERNAL_H
#define BRAIN_BINARY_BINARY_INTERNAL_H

/// Internals of the .brainexec reader and writer that the brainBinary
/// tests reach into. Not part of the public API: nothing outside
/// brainBinary may include this.
///
/// The framing is the same for every format version:
///
///   offset 0   8 bytes  magic "BRAINEXE"
///   offset 8   uint32   format version
///   offset 12  uint32   total file size in bytes, framing included
///   offset 16  payload  (layout depends on the format version)
///   size - 8   uint64   FNV-1a 64 of bytes [0, size - 8)
///
/// All integers are little-endian.

#include "brainBinary/binary.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace brain {
namespace internal {

inline constexpr size_t kMagicSize = 8;
inline constexpr uint8_t kMagic[kMagicSize] = {'B', 'R', 'A', 'I', 'N', 'E', 'X', 'E'};
inline constexpr size_t kVersionOffset = 8;
inline constexpr size_t kSizeOffset = 12;
inline constexpr size_t kHeaderSize = 16;
inline constexpr size_t kChecksumSize = 8;
/// The smallest well-framed image: a header, no payload, a checksum.
inline constexpr size_t kMinImageSize = kHeaderSize + kChecksumSize;

/// Offsets of the fixed part of a payload, from the file start. Named for
/// version 1, which set them; version 2 kept them and added its header
/// fields after the goal table instead.
inline constexpr size_t kV1TickRateOffset = 16;
inline constexpr size_t kV1SeedOffset = 24;
inline constexpr size_t kV1RigexecFormatVersionOffset = 32;
inline constexpr size_t kV1RegistryAbiVersionOffset = 36;
inline constexpr size_t kV1TableHashOffset = 40;
inline constexpr size_t kV1EntryMachineOffset = 48;
inline constexpr size_t kV1ManipReleaseBlendTicksOffset = 52;
inline constexpr size_t kV1ManipHeldSlotOffset = 56;
inline constexpr size_t kV1OpStateWordsOffset = 60;
/// The slot table's count; the first slot (its type byte) follows it.
inline constexpr size_t kV1SlotCountOffset = 64;

/// FNV-1a 64 of \p size bytes.
uint64_t Fnv1a64(const uint8_t *bytes, size_t size);

/// One step of the upgrader: rewrites the payload of a file of
/// \p fromVersion into the payload layout of fromVersion + 1. Returns
/// false with a reason in \p error when the payload cannot be upgraded.
struct UpgradeStep {
    uint32_t fromVersion;
    bool (*upgrade)(const std::vector<uint8_t> &payload,
                    std::vector<uint8_t> *upgraded, std::string *error);
};

/// Upgrades \p payload in place from \p fromVersion to \p toVersion by
/// applying the step of each version in between, in sequence. Refuses when
/// fromVersion > toVersion, when a version on the way has no step, or when
/// a step fails; \p payload is then unspecified. For duplicate steps of
/// one version the first in the table is used.
bool UpgradePayload(uint32_t fromVersion, uint32_t toVersion,
                    const UpgradeStep *steps, size_t stepCount,
                    std::vector<uint8_t> *payload, std::string *error);

/// ReadProgram with the upgrader table given by the caller instead of the
/// built-in one. ReadProgram is this with the built-in table.
bool ReadProgramWithUpgraders(const uint8_t *bytes, size_t size,
                              const UpgradeStep *steps, size_t stepCount,
                              Program *program, std::string *error);

/// Frames \p payload as a .brainexec image of \p version: magic, version,
/// size, payload, checksum. Fails when the image would exceed 4 GiB.
bool WrapPayload(uint32_t version, const std::vector<uint8_t> &payload,
                 std::vector<uint8_t> *image, std::string *error);

/// Rewrites the size field and the checksum of \p image to match its
/// current bytes. Returns false when it is shorter than kMinImageSize or
/// longer than 4 GiB.
bool SealImage(std::vector<uint8_t> *image);

} // namespace internal
} // namespace brain

#endif
