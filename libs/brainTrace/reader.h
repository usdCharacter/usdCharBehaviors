#ifndef BRAIN_TRACE_READER_H
#define BRAIN_TRACE_READER_H

/// Reading a .braintrace: seeking to any tick, iterating frames, the
/// debugger's queries, resuming a live Brain from a recorded tick, the
/// determinism checker (VerifyTrace) and the desync finder (DiffTraces).
/// USD-free.
///
/// Hostile input: Open never reads outside the bytes it is given, checks
/// every count against the bytes left before allocating for it, and
/// refuses or stops at anything malformed. A file that ends early (a crash
/// while recording) or whose tail is damaged opens up to its last whole
/// chunk, with IsTruncated set and the reason in GetWarning. Open checks
/// every chunk once (checksum and the structure of every frame), so no
/// later call can meet a malformed frame.
///
/// Threads: Open changes the reader; afterwards every const method may be
/// called from any number of threads at once (they keep no caches).

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"
#include "brainTrace/format.h"
#include "brainTrace/recorder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace brain {

/// One entry of machine M into state S (TraceReader::FindStateEntries).
struct TraceStateEntry {
    uint64_t tick = 0;
    /// The fired transition into S on that tick, or kNone when S was
    /// entered without one (the machine's initial state on its parent's
    /// entry, or a goal).
    uint32_t transition = kNone;
};

/// One EmitEvent call (TraceReader::ListEvents).
struct TraceEvent {
    uint64_t tick = 0;
    HostCall call;
};

class TraceReader {
public:
    static constexpr size_t npos = ~size_t(0);

    TraceReader();
    ~TraceReader();
    TraceReader(TraceReader &&) noexcept;
    TraceReader &operator=(TraceReader &&) noexcept;
    TraceReader(const TraceReader &) = delete;
    TraceReader &operator=(const TraceReader &) = delete;

    /// Opens the trace in \p bytes. \p program is the program it was
    /// recorded with; null takes the embedded one, or none (labels and
    /// Resume are then unavailable; everything else works). A program
    /// whose content hash is not the header's is refused unless
    /// \p allowProgramMismatch. False with the reason when the header is
    /// unreadable or of another format; a damaged or missing tail is a
    /// warning, not a failure.
    bool Open(std::vector<uint8_t> bytes, std::shared_ptr<const Program> program,
              std::string *error, bool allowProgramMismatch = false);
    bool OpenFile(const std::string &path, std::shared_ptr<const Program> program,
                  std::string *error, bool allowProgramMismatch = false);

    const TraceHeader &GetHeader() const;
    /// The program given to Open or the embedded one; may be null.
    const std::shared_ptr<const Program> &GetProgram() const;
    /// True when GetProgram's content hash is the header's.
    bool ProgramMatches() const;
    /// True when the file ended before its index or a chunk was damaged:
    /// the frames are those before the first bad chunk.
    bool IsTruncated() const;
    /// Why IsTruncated, or that the index disagreed with the chunks; empty
    /// for a sound file.
    const std::string &GetWarning() const;
    /// The bytes as opened.
    const std::vector<uint8_t> &GetBytes() const;

    size_t GetFrameCount() const;
    size_t GetKeyframeCount() const;
    /// Ticks of the first and last frame; 0 for an empty trace.
    uint64_t GetFirstTick() const;
    uint64_t GetLastTick() const;
    uint64_t GetFrameTick(size_t index) const;
    /// The frame index of \p tick, or npos when no frame has that tick.
    /// O(log n).
    size_t FindFrame(uint64_t tick) const;
    /// Decodes frame \p index as stored. False for an index out of range.
    bool GetFrame(size_t index, TraceFrame *frame) const;

    /// The full state at \p tick: the nearest keyframe at or before it,
    /// with the deltas up to it applied. O(log n + keyframe interval).
    /// False when no frame has that tick.
    bool Seek(uint64_t tick, TraceState *state) const;
    /// Moves \p state (from Seek or a previous Step) to the next frame.
    /// False at the end of the trace.
    bool Step(TraceState *state) const;

    /// The last tick at or before \p tick on which slot \p slot changed
    /// value (meta-only writes do not count). A slot holds its value from
    /// the first frame; that frame's tick is returned when it never
    /// changed after it. False for a slot out of range or a tick before
    /// the first frame.
    bool LastSlotChange(uint32_t slot, uint64_t tick, uint64_t *changedAt) const;
    /// Every tick on which machine \p machine entered state \p state, with
    /// the transition that took it there. A transition from S to S counts.
    std::vector<TraceStateEntry> FindStateEntries(uint32_t machine,
                                                  uint32_t state) const;
    /// The EmitEvent calls of the frames whose ticks lie in [from, to].
    std::vector<TraceEvent> ListEvents(uint64_t from, uint64_t to) const;

    /// Puts \p brain in the recorded state of \p tick: Restore from the
    /// nearest keyframe at or before it, then replay the recorded inputs
    /// of the ticks after it, ticking the brain, up to \p tick. The brain
    /// must be of the trace's program and seed (Restore refuses another).
    /// The replayed ticks call the brain's host; pass that host as
    /// \p host when it is a TraceHost, and it answers no sensor during
    /// the replay (the recorded answers are injected instead) and its log
    /// is emptied afterwards. A TraceRecorder attached to the brain sees
    /// the result as a seam. Afterwards GetTick() == tick and the brain is
    /// as it was when that tick was captured: with the inputs that arrived
    /// between the tick and its capture (TraceFrame::carried) already fed.
    /// The caller may continue or branch from there.
    bool Resume(uint64_t tick, Brain *brain, TraceHost *host,
                std::string *error) const;

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

/// What VerifyTrace or DiffTraces found first.
enum class DivergenceKind : uint8_t {
    None = 0,
    /// The program cannot reproduce the trace at all (another program
    /// whose trace does not start at tick 0, or a brain that cannot be
    /// created).
    Program,
    /// A keyframe snapshot the program refuses to Restore.
    Restore,
    /// Ticks or frame layout differ (DiffTraces).
    Frame,
    Input,
    Slot,
    SlotMeta,
    ActiveState,
    Blending,
    FiredTransitions,
    OutChannel,
    HostCall,
    Snapshot,
};

/// "none", "program", "restore", "frame", "input", "slot", "slot-meta",
/// "active-state", "blending", "fired", "out-channel", "host-call",
/// "snapshot".
const char *DivergenceKindName(DivergenceKind kind);

struct Divergence {
    DivergenceKind kind = DivergenceKind::None;
    uint64_t tick = 0;
    /// The slot, machine, channel, or position in the tick's input or host
    /// call list; kNone when it does not apply.
    uint32_t index = kNone;
    /// The recorded (or first trace's) and recomputed (or second trace's)
    /// value, as stable text.
    std::string expected;
    std::string actual;
    /// One line: what differed, with labels when a program is at hand.
    std::string message;
};

struct VerifyReport {
    bool ok = false;
    /// Ticks re-simulated and compared.
    uint64_t ticksChecked = 0;
    /// Keyframes the replay restored from: the first, and one after each
    /// seam.
    uint64_t restores = 0;
    bool programMatches = false;
    Divergence first;
};

struct VerifyOptions {
    /// Compare every keyframe's snapshot bytes with the replay's (only
    /// when the program matches; a snapshot names its program).
    bool compareSnapshots = true;
};

/// The determinism checker: re-simulates the whole trace with \p program
/// from the recorded inputs (restoring the first keyframe, and the
/// keyframe after each seam) and compares, every tick, the consumed
/// inputs, every slot and its meta, the active states and blend flags,
/// the fired transitions, the out channels and the host calls (a sensor
/// query whose answer the recording holds is replayed without asking a
/// host, so it is not compared), and every keyframe's snapshot. The
/// report names the first tick that differs. A trace recorded in an
/// engine and verified in the DCC passes only if both builds run the
/// brain bit for bit alike.
///
/// With a program other than the trace's, a trace that starts at tick 0
/// is re-simulated from a fresh brain (nothing can be restored) and the
/// first observable difference is reported; otherwise the report is a
/// Program divergence.
VerifyReport VerifyTrace(const TraceReader &reader,
                         std::shared_ptr<const Program> program,
                         const VerifyOptions &options = VerifyOptions());

struct DiffReport {
    bool identical = false;
    /// The headers name another program, seed or table sizes.
    bool headersDiffer = false;
    std::string headerNote;
    /// The ticks both traces hold, compared.
    uint64_t firstTick = 0;
    uint64_t lastTick = 0;
    uint64_t ticksCompared = 0;
    Divergence first;
};

/// Compares two traces tick by tick over the ticks both hold, for
/// cross-platform desync hunting: the first tick whose inputs, slots,
/// states, fired transitions, out channels or host calls differ, and
/// what differed. Labels come from \p a's program when it has one.
DiffReport DiffTraces(const TraceReader &a, const TraceReader &b);

} // namespace brain

#endif
