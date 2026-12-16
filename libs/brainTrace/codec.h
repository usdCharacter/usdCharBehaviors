#ifndef BRAIN_TRACE_CODEC_H
#define BRAIN_TRACE_CODEC_H

/// Internals of the .braintrace reader and writer: the byte layout's
/// constants, a growable byte buffer, a bounds-checked reader, and the
/// encoders and decoders of values, host calls, frames, the header and
/// the chunks. Not part of the public API: only brainTrace and its tests
/// include this. docs/trace.md is the layout in prose.
///
///   header   "BRAINTRC" u32 version u32 headerSize u32 flags
///            u32 keyframeInterval u64 programHash f64 tickRate u64 seed
///            u32 x 9 table sizes, u32 embeddedSize, embedded bytes,
///            u64 FNV-1a 64 of the header before it
///   chunk    "FRMS" u32 payloadSize u64 firstTick u32 frameCount
///            u32 flags, payload (frames), u64 FNV-1a 64 of the chunk
///            before it
///   index    "INDX" u32 count, count x (u64 firstTick u64 offset
///            u32 frameCount u32 0), u64 FNV-1a 64 of the index before it
///   trailer  "TEND" u32 chunkCount u64 indexOffset u64 FNV-1a 64 of the
///            16 bytes before it
///
/// Integers and float bits are little-endian.

#include "brainTrace/format.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace brain {
namespace traceCodec {

inline constexpr uint8_t kMagic[8] = {'B', 'R', 'A', 'I', 'N', 'T', 'R', 'C'};
inline constexpr uint8_t kChunkTag[4] = {'F', 'R', 'M', 'S'};
inline constexpr uint8_t kIndexTag[4] = {'I', 'N', 'D', 'X'};
inline constexpr uint8_t kTrailerTag[4] = {'T', 'E', 'N', 'D'};

/// Header: the fixed part, up to and including the embedded size.
inline constexpr size_t kHeaderFixedSize = 88;
inline constexpr size_t kChunkHeaderSize = 24;
inline constexpr size_t kChecksumSize = 8;
inline constexpr size_t kIndexEntrySize = 24;
inline constexpr size_t kTrailerSize = 24;

/// Header flags.
inline constexpr uint32_t kHeaderEmbedsProgram = 1u << 0;
/// Chunk flags: the chunk's first frame is a keyframe (always set by
/// format 1).
inline constexpr uint32_t kChunkStartsWithKeyframe = 1u << 0;
/// Frame flags.
inline constexpr uint8_t kFrameKeyframe = 1u << 0;
inline constexpr uint8_t kFrameSeam = 1u << 1;

/// An embedded program larger than this is refused (the .brainexec
/// framing's own limit is 4 GiB; a trace header has no use for more).
inline constexpr uint32_t kMaxEmbeddedProgram = 1u << 30;
/// A snapshot larger than this is refused.
inline constexpr uint32_t kMaxSnapshotBytes = 1u << 30;

/// Size of one element of host kind \p hostKind; 0 for a kind the brain
/// never writes.
size_t HostKindBytes(uint8_t hostKind);

/// Bytes appended at the end; grows only when its capacity is reached, so
/// a buffer reused after Clear allocates nothing once it has been as
/// large as it gets.
class ByteBuffer {
public:
    void
    Clear()
    {
        _size = 0;
    }
    size_t
    Size() const
    {
        return _size;
    }
    const uint8_t *
    Data() const
    {
        return _bytes.data();
    }
    uint8_t *
    Data()
    {
        return _bytes.data();
    }
    /// Makes room for at least \p bytes in total without changing Size.
    void Reserve(size_t bytes);
    /// Appends \p n bytes and returns where they go.
    uint8_t *Grow(size_t n);
    void Bytes(const void *data, size_t n);
    void U8(uint8_t v);
    void U32(uint32_t v);
    void U64(uint64_t v);
    void F32(float v);
    void F64(double v);
    /// Overwrites 4 bytes at \p offset.
    void PatchU32(size_t offset, uint32_t v);
    void Truncate(size_t size);

private:
    std::vector<uint8_t> _bytes;
    size_t _size = 0;
};

/// Reads little-endian fields from [begin, end). A read past the end sets
/// the failed flag and returns 0; nothing ever reads outside the range.
class ByteReader {
public:
    ByteReader(const uint8_t *data, size_t size)
        : _data(data), _size(size)
    {
    }
    bool
    Failed() const
    {
        return _failed;
    }
    size_t
    Position() const
    {
        return _pos;
    }
    size_t
    Remaining() const
    {
        return _failed ? 0 : _size - _pos;
    }
    void
    Fail()
    {
        _failed = true;
    }
    uint8_t U8();
    uint32_t U32();
    uint64_t U64();
    float F32();
    double F64();
    /// Copies \p n bytes to \p out.
    bool Bytes(void *out, size_t n);
    /// A pointer to the next \p n bytes, skipped; null when they are not
    /// all there.
    const uint8_t *Take(size_t n);

private:
    const uint8_t *_data;
    size_t _size;
    size_t _pos = 0;
    bool _failed = false;
};

/// Value: u8 type, then the i32 of Bool, Int and Event or the type's
/// float components as f32 bits. Unused components are not stored.
void EncodeValue(ByteBuffer &out, const Value &value);
/// False for a type that is not a ValueType or a short read.
bool DecodeValue(ByteReader &in, Value *value);

/// Host call record as HostCall describes it.
void EncodeHostCall(ByteBuffer &out, const HostCall &call);
bool DecodeHostCall(ByteReader &in, HostCall *call, std::string *error);

/// InputEvent record: u8 kind, u32 index, u32 source, f32 confidence,
/// value. The tick is the frame's.
void EncodeInput(ByteBuffer &out, const InputEvent &event);
bool DecodeInput(ByteReader &in, uint64_t tick, InputEvent *event,
                 std::string *error);

/// One frame record; \p header bounds every index.
void EncodeFrame(ByteBuffer &out, const TraceFrame &frame);
bool DecodeFrame(ByteReader &in, const TraceHeader &header, TraceFrame *frame,
                 std::string *error);

/// The header block, checksum included.
void EncodeHeader(ByteBuffer &out, const TraceHeader &header);
/// Reads a header block at the start of \p bytes (already at
/// kTraceFormatVersion); \p headerSize is set to its size.
bool DecodeHeader(const uint8_t *bytes, size_t size, TraceHeader *header,
                  size_t *headerSize, std::string *error);

/// A chunk: its header, \p frames (the concatenated frame records, the
/// first a keyframe) and its checksum.
void EncodeChunk(ByteBuffer &out, uint64_t firstTick, uint32_t frameCount,
                 const uint8_t *frames, size_t frameBytes);

struct IndexEntry {
    uint64_t firstTick = 0;
    uint64_t offset = 0;
    uint32_t frameCount = 0;
};

/// The index block and the trailer, for an index that starts at
/// \p indexOffset.
void EncodeIndexAndTrailer(ByteBuffer &out, const std::vector<IndexEntry> &entries,
                           uint64_t indexOffset);

/// A whole file: header, one chunk per keyframe group of \p frames, index
/// and trailer. False when the frames do not form keyframe groups.
bool EncodeTrace(const TraceHeader &header, const std::vector<TraceFrame> &frames,
                 std::vector<uint8_t> *bytes, std::string *error);

/// One step of the upgrader: rewrites a whole image of \p fromVersion into
/// an image of fromVersion + 1.
struct UpgradeStep {
    uint32_t fromVersion;
    bool (*upgrade)(const std::vector<uint8_t> &image,
                    std::vector<uint8_t> *upgraded, std::string *error);
};

/// The built-in upgrader table (empty: format 1 is the first).
const UpgradeStep *BuiltinUpgradeSteps(size_t *count);

/// Brings \p image from its stamped version to \p toVersion by the steps
/// of \p steps, one version at a time. Refuses a newer version, a version
/// with no step, and a step that fails.
bool UpgradeImage(std::vector<uint8_t> *image, uint32_t toVersion,
                  const UpgradeStep *steps, size_t stepCount, std::string *error);

} // namespace traceCodec
} // namespace brain

#endif
