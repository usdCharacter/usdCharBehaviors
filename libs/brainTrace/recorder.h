#ifndef BRAIN_TRACE_RECORDER_H
#define BRAIN_TRACE_RECORDER_H

/// Recording a brain for the rewind-style debugger: TraceHost logs every
/// host call of a tick, TraceRecorder captures one frame per tick into a
/// bounded in-memory ring (the rewind buffer) and, off the tick path,
/// writes the ring to a .braintrace file or streams it there. USD-free.
///
/// Threads: a TraceHost, the TraceRecorder over it and the Brain are used
/// from one thread at a time, the brain's. Nothing in brainTrace takes a
/// lock. A finished file (or bytes from SaveRing or a memory output) may
/// be opened by a TraceReader on any thread.
///
/// Allocation: once warm, CaptureFrame allocates nothing. Its buffers
/// (the frame scratch, the host call log, the snapshot buffer, the
/// recording the Brain appends to) grow only when a tick needs more than
/// any tick before it, and the ring is allocated once by Attach.
/// SaveRing, StartStream, Drain and FinishStream allocate and do I/O;
/// call them between ticks, not from inside one.

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"
#include "brainTrace/format.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace brain {

namespace traceCodec {
class ByteBuffer;
}

/// A Host decorator: forwards every call to the host it wraps, unchanged,
/// and returns what that host returns, and while a TraceRecorder is
/// attached also appends the call to the recorder's log. Create the Brain
/// with a TraceHost as its host (Brain has no way to change its host
/// later); without a recorder it only forwards.
class TraceHost : public Host {
public:
    /// \p inner may be null: calls are then logged only, rig writes report
    /// success and no sensor is answered.
    explicit TraceHost(Host *inner = nullptr);
    ~TraceHost() override;
    TraceHost(const TraceHost &) = delete;
    TraceHost &operator=(const TraceHost &) = delete;

    Host *
    GetInner() const
    {
        return _inner;
    }
    void
    SetInner(Host *inner)
    {
        _inner = inner;
    }

    /// While on, QuerySensor answers nothing and does not reach the inner
    /// host: a recording holds every answer that was taken, and a replay
    /// injects those, so a sensor asked during a replay is one that got no
    /// answer in the recorded run. TraceReader::Resume turns it on for the
    /// ticks it replays.
    void
    SetReplaying(bool on)
    {
        _replaying = on;
    }
    bool
    IsReplaying() const
    {
        return _replaying;
    }

    /// Starts or stops logging into \p log (null stops). Used by
    /// TraceRecorder and by VerifyTrace.
    void SetLog(traceCodec::ByteBuffer *log, uint32_t *count);
    /// Empties the log it writes to, if any.
    void ClearLog();

    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override;
    bool ResetRigInput(uint32_t input) override;
    void CommitRigInputs() override;
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override;
    void EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount) override;
    void MoveCapsule(const float velocity[3], float dt) override;
    void MoveCapsuleOutput(uint32_t output, const float velocity[3],
                           float dt) override;
    void OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit) override;

private:
    void _LogCapsule(uint32_t output, const float velocity[3], float dt);

    Host *_inner;
    bool _replaying = false;
    traceCodec::ByteBuffer *_log = nullptr;
    uint32_t *_count = nullptr;
};

struct TraceOptions {
    /// A keyframe on every tick that is a multiple of this (at least 1).
    uint32_t keyframeInterval = 60;
    /// The rewind buffer's size in bytes. Keyframe groups are dropped,
    /// oldest first, to make room.
    size_t ringBytes = size_t(8) << 20;
    /// When above 0: the ring also drops the oldest keyframe group once the
    /// groups after it still cover this many seconds ("the last N
    /// seconds"), and holds at most that many ticks plus one keyframe
    /// interval. 0 keeps as much as ringBytes holds.
    double ringSeconds = 0;
    /// The seed the brain was created with; Attach checks it. Without
    /// useSeed the program's seed (what Brain::Create without a seed uses).
    bool useSeed = false;
    uint64_t seed = 0;
    /// Files written carry the program's .brainexec bytes, so they open
    /// without it.
    bool embedProgram = false;
};

/// Where SaveRing and a stream write. Write must take all the bytes or
/// fail with a reason.
class TraceOutput {
public:
    virtual ~TraceOutput() = default;
    virtual bool Write(const uint8_t *bytes, size_t size, std::string *error) = 0;
    /// Called after every chunk, so a crash loses at most the group being
    /// recorded and what was not drained.
    virtual bool Flush(std::string *error)
    {
        (void)error;
        return true;
    }
};

/// Appends to a byte vector.
class TraceMemoryOutput : public TraceOutput {
public:
    std::vector<uint8_t> bytes;
    bool Write(const uint8_t *data, size_t size, std::string *error) override;
};

/// Writes a file, created or truncated by Open.
class TraceFileOutput : public TraceOutput {
public:
    TraceFileOutput() = default;
    ~TraceFileOutput() override;
    TraceFileOutput(const TraceFileOutput &) = delete;
    TraceFileOutput &operator=(const TraceFileOutput &) = delete;

    bool Open(const std::string &path, std::string *error);
    /// Flushes and closes; false when a write failed on the way.
    bool Close(std::string *error);
    bool Write(const uint8_t *data, size_t size, std::string *error) override;
    bool Flush(std::string *error) override;

private:
    std::FILE *_file = nullptr;
    std::string _path;
};

/// Records a Brain, one frame per tick.
///
/// What a frame holds (format.h, TraceFrame): the slots, machines and out
/// channels that changed since the previous frame, the transitions
/// fired, the inputs the tick consumed (taken from the Brain's recording,
/// which the recorder switches on and empties after every frame: while a
/// recorder is attached the Brain's recording belongs to it), and every
/// host call of the tick (from the TraceHost). A keyframe holds the whole
/// state and a Brain::Snapshot.
///
/// Recording does not change the brain: the recorder reads it through
/// const getters and Snapshot, and the TraceHost forwards every call and
/// answer unchanged. A run with and without a recorder is bit-identical.
///
/// Ticks that go backwards (a Restore for a rollback) or skip ahead (ticks
/// run without a capture) start a seam: the ring drops the frames of the
/// abandoned ticks and the frame is a keyframe marked as a seam, so a
/// trace always holds the history the brain ended up with. A stream
/// keeps groups it already wrote; frames that go back over them are left
/// out until the next keyframe past them.
class TraceRecorder {
public:
    TraceRecorder();
    ~TraceRecorder();
    TraceRecorder(const TraceRecorder &) = delete;
    TraceRecorder &operator=(const TraceRecorder &) = delete;

    /// Starts recording \p brain, which must have been created with
    /// \p host as its host. Captures the current state as the first
    /// keyframe. False, attaching nothing, when the options are out of
    /// range, the seed does not match the brain, the ring cannot hold one
    /// keyframe, or the program cannot be hashed. Allocates the ring.
    bool Attach(Brain *brain, TraceHost *host, const TraceOptions &options,
                std::string *error);
    /// Stops recording: the TraceHost stops logging and the Brain's
    /// recording is switched off and emptied. The ring is kept, so
    /// SaveRing still works; a stream must be finished first.
    void Detach();
    bool
    IsAttached() const
    {
        return _brain != nullptr;
    }

    /// Ticks the brain and captures the frame.
    void Tick();
    /// Captures the frame of the tick the brain just ran, for callers that
    /// call Brain::Tick themselves; call it right after each Tick.
    void CaptureFrame();
    /// Makes the next frame a keyframe.
    void
    RequestKeyframe()
    {
        _forceKeyframe = true;
    }
    /// Tells the recorder the brain was restored (Brain::Restore) since
    /// the last capture. A Restore to an earlier tick is noticed without
    /// it; a Restore to the tick of the last capture is not, so a rollback
    /// of zero ticks must call this right after the Restore, before
    /// feeding the next tick. It drops what was fed since the last
    /// capture from the recording (the Brain's recording included).
    void NoteRestore();

    const TraceHeader &
    GetHeader() const
    {
        return _header;
    }
    /// Frames in the ring, and the ticks of its first and last frame (0
    /// when empty).
    size_t GetRingFrameCount() const;
    uint64_t GetRingFirstTick() const;
    uint64_t GetRingLastTick() const;
    size_t GetRingBytesUsed() const;
    /// Frames that could not be kept: a single keyframe larger than the
    /// ring.
    uint64_t
    GetDroppedFrames() const
    {
        return _dropped;
    }
    /// Frames the stream never got: groups the ring dropped before Drain
    /// wrote them, and frames that went back over groups already written.
    uint64_t
    GetStreamSkippedFrames() const
    {
        return _streamSkipped;
    }

    /// Writes the ring as a complete .braintrace file.
    bool SaveRing(TraceOutput *out, std::string *error) const;

    /// Starts streaming to \p out: writes the header now, and the frames
    /// from the oldest the ring holds. Drain then writes every completed
    /// keyframe group; FinishStream writes the rest and the index.
    bool StartStream(TraceOutput *out, std::string *error);
    bool Drain(std::string *error);
    bool FinishStream(std::string *error);
    bool
    IsStreaming() const
    {
        return _stream != nullptr;
    }

private:
    struct FrameRecord {
        size_t offset = 0;
        uint32_t size = 0;
        uint64_t tick = 0;
        uint64_t sequence = 0;
        bool keyframe = false;
    };

    void _Capture(bool first);
    void _EncodeFrame(uint64_t tick, bool keyframe, bool seam);
    void _CommitState();
    bool _Fits(size_t size, size_t *at) const;
    void _EvictOldestGroup();
    void _DropFramesFrom(uint64_t tick);
    bool _Insert(size_t size, bool keyframe, size_t *at);
    const FrameRecord &_Record(size_t k) const;
    size_t _GroupEnd(size_t first) const;
    bool _WriteGroup(TraceOutput *out, size_t first, size_t end, bool seam,
                     uint64_t *offset, std::vector<uint64_t> *index,
                     std::string *error) const;
    bool _DrainGroups(bool finishing, std::string *error);
    void _TakeInputs(uint64_t tick);

    Brain *_brain = nullptr;
    TraceHost *_host = nullptr;
    TraceOptions _options;
    TraceHeader _header;
    uint64_t _ringTicks = 0;

    // Last captured state, the base of the next delta.
    std::vector<Value> _slots;
    std::vector<SlotMeta> _meta;
    std::vector<uint32_t> _active;
    std::vector<uint8_t> _blending;
    std::vector<uint32_t> _outChannels; // the Out channels, ascending
    std::vector<Value> _outs;
    bool _haveFrame = false;
    uint64_t _lastTick = 0;
    bool _forceKeyframe = false;
    bool _forceSeam = false;

    // Scratch, reused every frame.
    std::unique_ptr<traceCodec::ByteBuffer> _frame;
    std::unique_ptr<traceCodec::ByteBuffer> _calls;
    uint32_t _callCount = 0;
    std::vector<uint8_t> _snapshot;
    std::vector<InputEvent> _inputs;   // this frame's inputs
    std::vector<InputEvent> _carry;    // arrived for the next tick

    // The ring.
    std::vector<uint8_t> _arena;
    size_t _head = 0;
    std::vector<FrameRecord> _records;
    size_t _first = 0;
    size_t _count = 0;
    size_t _ringUsed = 0;
    size_t _keyframesInRing = 0;
    uint64_t _nextSequence = 0;
    uint64_t _dropped = 0;

    // The stream.
    TraceOutput *_stream = nullptr;
    uint64_t _streamNextSequence = 0;
    uint64_t _streamLastTick = 0;
    bool _streamWroteFrame = false;
    bool _streamGap = false;
    uint64_t _streamOffset = 0;
    /// Per chunk written: first tick, offset, frame count.
    std::vector<uint64_t> _streamIndex;
    uint64_t _streamSkipped = 0;
};

} // namespace brain

#endif
