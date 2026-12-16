#include "brainTrace/reader.h"

#include "brainBinary/binary.h"
#include "brainTrace/codec.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace brain {

using traceCodec::ByteReader;

namespace {

bool
Fail(std::string *error, const std::string &why)
{
    if (error)
        *error = why;
    return false;
}

struct FrameRef {
    uint64_t tick = 0;
    size_t offset = 0; // from the file start
    size_t size = 0;
    bool keyframe = false;
    bool seam = false;
};

/// Applies \p frame to \p state: a keyframe replaces everything, a delta
/// changes what it lists.
void
ApplyFrame(const TraceHeader &header, TraceFrame &&frame, size_t index,
           TraceState *state)
{
    if (frame.keyframe) {
        state->slots.assign(header.slotCount, Value());
        state->slotMeta.assign(header.slotCount, SlotMeta());
        state->activeStates.assign(header.machineCount, kNone);
        state->blending.assign(header.machineCount, 0);
        state->hasOut.assign(header.channelCount, 0);
        state->outs.assign(header.channelCount, Value());
        state->keyframeTick = frame.tick;
    }
    for (const TraceSlotChange &c : frame.slots) {
        state->slots[c.slot] = c.value;
        state->slotMeta[c.slot] = c.meta;
    }
    for (const TraceMachineChange &c : frame.machines) {
        state->activeStates[c.machine] = c.activeState;
        state->blending[c.machine] = c.blending ? 1 : 0;
    }
    for (const TraceOutChange &c : frame.outs) {
        state->hasOut[c.channel] = 1;
        state->outs[c.channel] = c.value;
    }
    state->tick = frame.tick;
    state->frameIndex = index;
    state->frame = std::move(frame);
}

} // namespace

struct TraceReader::Impl {
    std::vector<uint8_t> bytes;
    TraceHeader header;
    std::shared_ptr<const Program> program;
    bool programMatches = false;
    bool truncated = false;
    std::string warning;
    std::vector<FrameRef> frames;
    std::vector<size_t> keyframes; // frame indices
    uint32_t lastCarried = 0;      // carried count of the last frame scanned

    /// The first \p count inputs of frame \p index, when that frame
    /// continues the one before it (they are the earlier frame's carried
    /// inputs); none otherwise.
    void
    CarriedInputs(size_t index, uint32_t count, std::vector<InputEvent> *events) const
    {
        events->clear();
        TraceFrame next;
        if (count == 0 || index >= frames.size() || frames[index].seam ||
            !Decode(index, &next))
            return;
        events->assign(next.inputs.begin(),
                       next.inputs.begin() + long(std::min<size_t>(count, next.inputs.size())));
    }

    bool
    Decode(size_t index, TraceFrame *frame) const
    {
        const FrameRef &ref = frames[index];
        ByteReader in(bytes.data() + ref.offset, ref.size);
        std::string error;
        if (!traceCodec::DecodeFrame(in, header, frame, &error))
            return false;
        frame->seam = ref.seam;
        return true;
    }

    /// The last keyframe at or before frame \p index.
    size_t
    KeyframeAtOrBefore(size_t index) const
    {
        auto it = std::upper_bound(keyframes.begin(), keyframes.end(), index);
        return *(it - 1); // frame 0 is a keyframe
    }

    /// The last frame whose tick is at most \p tick, or npos.
    size_t
    FrameAtOrBefore(uint64_t tick) const
    {
        auto it = std::upper_bound(
            frames.begin(), frames.end(), tick,
            [](uint64_t t, const FrameRef &f) { return t < f.tick; });
        if (it == frames.begin())
            return npos;
        return size_t(it - frames.begin()) - 1;
    }

    /// Scans the chunks after the header; sets truncated and warning at
    /// the first one that is cut short or damaged.
    void Scan(size_t start);
    bool ScanChunk(size_t at, size_t *next, std::string *why);
    void CheckIndex(size_t at, const std::vector<traceCodec::IndexEntry> &chunks);
};

bool
TraceReader::Impl::ScanChunk(size_t at, size_t *next, std::string *why)
{
    const size_t size = bytes.size();
    if (size - at < traceCodec::kChunkHeaderSize + traceCodec::kChecksumSize)
        return Fail(why, "the chunk at offset " + std::to_string(at) + " is cut short");
    ByteReader head(bytes.data() + at, traceCodec::kChunkHeaderSize);
    head.Take(4);
    const uint32_t payload = head.U32();
    const uint64_t firstTick = head.U64();
    const uint32_t frameCount = head.U32();
    const uint32_t flags = head.U32();
    const size_t total = traceCodec::kChunkHeaderSize + size_t(payload) +
                         traceCodec::kChecksumSize;
    if (payload > size - at || total > size - at)
        return Fail(why, "the chunk at offset " + std::to_string(at) + " is cut short");
    const uint64_t sum = ByteReader(bytes.data() + at + total - 8, 8).U64();
    if (TraceFnv1a64(bytes.data() + at, total - 8) != sum)
        return Fail(why, "the chunk at offset " + std::to_string(at) +
                             " fails its checksum");
    if (flags != traceCodec::kChunkStartsWithKeyframe)
        return Fail(why, "the chunk at offset " + std::to_string(at) +
                             " has unknown flags");
    if (frameCount == 0)
        return Fail(why, "the chunk at offset " + std::to_string(at) + " is empty");

    const size_t payloadAt = at + traceCodec::kChunkHeaderSize;
    ByteReader in(bytes.data() + payloadAt, payload);
    std::vector<FrameRef> found;
    TraceFrame frame;
    uint64_t previous = frames.empty() ? 0 : frames.back().tick;
    bool havePrevious = !frames.empty();
    uint32_t carried = lastCarried;
    for (uint32_t k = 0; k < frameCount; ++k) {
        const size_t begin = in.Position();
        std::string error;
        if (!traceCodec::DecodeFrame(in, header, &frame, &error))
            return Fail(why, "the chunk at offset " + std::to_string(at) + ": " + error);
        if ((k == 0) != frame.keyframe)
            return Fail(why, "the chunk at offset " + std::to_string(at) +
                                 (k == 0 ? " does not start with a keyframe"
                                         : " holds a keyframe after its first frame"));
        if (k == 0 && frame.tick != firstTick)
            return Fail(why, "the chunk at offset " + std::to_string(at) +
                                 " names first tick " + std::to_string(firstTick) +
                                 " but its first frame is of tick " +
                                 std::to_string(frame.tick));
        if (havePrevious && frame.tick <= previous)
            return Fail(why, "the frame of tick " + std::to_string(frame.tick) +
                                 " does not come after tick " +
                                 std::to_string(previous));
        const bool gap = !havePrevious || frame.tick != previous + 1;
        if (gap && !frame.keyframe)
            return Fail(why, "the frame of tick " + std::to_string(frame.tick) +
                                 " follows a gap but is not a keyframe");
        if (!gap && !frame.seam) {
            // The previous frame's carried inputs open this one's list.
            if (carried > frame.inputs.size())
                return Fail(why, "the frame of tick " + std::to_string(previous) +
                                     " carries more inputs than the next frame holds");
            for (uint32_t c = 0; c < carried; ++c)
                if (frame.inputs[c].kind != InputEvent::Kind::Tap &&
                    frame.inputs[c].kind != InputEvent::Kind::SourceEnabled)
                    return Fail(why, "the frame of tick " + std::to_string(frame.tick) +
                                         " has a carried input that is not a tap feed "
                                         "or a source switch");
        }
        carried = frame.carried;
        FrameRef ref;
        ref.tick = frame.tick;
        ref.offset = payloadAt + begin;
        ref.size = in.Position() - begin;
        ref.keyframe = frame.keyframe;
        ref.seam = frame.seam || gap;
        found.push_back(ref);
        previous = frame.tick;
        havePrevious = true;
    }
    if (in.Remaining() != 0)
        return Fail(why, "the chunk at offset " + std::to_string(at) +
                             " has bytes after its last frame");
    keyframes.push_back(frames.size());
    frames.insert(frames.end(), found.begin(), found.end());
    lastCarried = carried;
    *next = at + total;
    return true;
}

void
TraceReader::Impl::CheckIndex(size_t at,
                              const std::vector<traceCodec::IndexEntry> &chunks)
{
    const size_t size = bytes.size();
    ByteReader in(bytes.data() + at, size - at);
    in.Take(4);
    const uint32_t count = in.U32();
    if (in.Failed() || count > in.Remaining() / traceCodec::kIndexEntrySize) {
        truncated = true;
        warning = "the index at offset " + std::to_string(at) + " is cut short";
        return;
    }
    std::vector<traceCodec::IndexEntry> entries(count);
    for (traceCodec::IndexEntry &e : entries) {
        e.firstTick = in.U64();
        e.offset = in.U64();
        e.frameCount = in.U32();
        in.U32();
    }
    const size_t indexEnd = in.Position() + 8;
    const uint64_t sum = in.U64();
    if (in.Failed()) {
        truncated = true;
        warning = "the index at offset " + std::to_string(at) + " is cut short";
        return;
    }
    if (TraceFnv1a64(bytes.data() + at, indexEnd - 8) != sum) {
        truncated = true;
        warning = "the index fails its checksum";
        return;
    }
    if (in.Remaining() < traceCodec::kTrailerSize) {
        truncated = true;
        warning = "the file ends without its trailer";
        return;
    }
    const size_t trailerAt = at + indexEnd;
    ByteReader trailer(bytes.data() + trailerAt, traceCodec::kTrailerSize);
    const uint8_t *tag = trailer.Take(4);
    const uint32_t trailerCount = trailer.U32();
    const uint64_t indexOffset = trailer.U64();
    const uint64_t trailerSum = trailer.U64();
    if (std::memcmp(tag, traceCodec::kTrailerTag, 4) != 0 ||
        TraceFnv1a64(bytes.data() + trailerAt, 16) != trailerSum) {
        truncated = true;
        warning = "the trailer is damaged";
        return;
    }
    if (trailerCount != count || indexOffset != at) {
        warning = "the trailer disagrees with the index";
        return;
    }
    if (trailerAt + traceCodec::kTrailerSize != size) {
        warning = "the file has bytes after its trailer";
        return;
    }
    bool same = entries.size() == chunks.size();
    for (size_t k = 0; same && k < entries.size(); ++k)
        same = entries[k].firstTick == chunks[k].firstTick &&
               entries[k].offset == chunks[k].offset &&
               entries[k].frameCount == chunks[k].frameCount;
    if (!same)
        warning = "the index disagrees with the chunks; the chunks were used";
}

void
TraceReader::Impl::Scan(size_t start)
{
    std::vector<traceCodec::IndexEntry> chunks;
    size_t at = start;
    for (;;) {
        const size_t left = bytes.size() - at;
        if (left == 0) {
            truncated = true;
            warning = "the file ends without its index (the recording was cut "
                      "short); frames up to the last whole chunk were read";
            return;
        }
        if (left >= 4 && std::memcmp(bytes.data() + at, traceCodec::kIndexTag, 4) == 0) {
            CheckIndex(at, chunks);
            return;
        }
        if (left < 4 ||
            std::memcmp(bytes.data() + at, traceCodec::kChunkTag, 4) != 0) {
            truncated = true;
            warning = "unreadable bytes at offset " + std::to_string(at) +
                      "; frames up to the last whole chunk were read";
            return;
        }
        const size_t framesBefore = frames.size();
        size_t next = 0;
        std::string why;
        if (!ScanChunk(at, &next, &why)) {
            truncated = true;
            warning = why + "; frames up to the last whole chunk were read";
            return;
        }
        traceCodec::IndexEntry entry;
        entry.firstTick = frames[framesBefore].tick;
        entry.offset = at;
        entry.frameCount = uint32_t(frames.size() - framesBefore);
        chunks.push_back(entry);
        at = next;
    }
}

TraceReader::TraceReader() : _impl(std::make_unique<Impl>()) {}
TraceReader::~TraceReader() = default;
TraceReader::TraceReader(TraceReader &&) noexcept = default;
TraceReader &TraceReader::operator=(TraceReader &&) noexcept = default;

bool
TraceReader::Open(std::vector<uint8_t> bytes, std::shared_ptr<const Program> program,
                  std::string *error, bool allowProgramMismatch)
{
    auto impl = std::make_unique<Impl>();
    if (bytes.size() >= 12 &&
        std::memcmp(bytes.data(), traceCodec::kMagic, sizeof(traceCodec::kMagic)) == 0) {
        const uint32_t version = ByteReader(bytes.data() + 8, 4).U32();
        if (version != kTraceFormatVersion) {
            size_t stepCount = 0;
            const traceCodec::UpgradeStep *steps =
                traceCodec::BuiltinUpgradeSteps(&stepCount);
            if (!traceCodec::UpgradeImage(&bytes, kTraceFormatVersion, steps,
                                          stepCount, error))
                return false;
        }
    }
    impl->bytes = std::move(bytes);
    size_t headerSize = 0;
    if (!traceCodec::DecodeHeader(impl->bytes.data(), impl->bytes.size(),
                                  &impl->header, &headerSize, error))
        return false;

    if (!program && !impl->header.embeddedProgram.empty()) {
        const std::vector<uint8_t> &embedded = impl->header.embeddedProgram;
        if (TraceFnv1a64(embedded.data(), embedded.size()) != impl->header.programHash)
            return Fail(error, "the embedded program does not match the trace's "
                               "program hash");
        auto loaded = std::make_shared<Program>();
        std::string why;
        if (!ReadProgram(embedded.data(), embedded.size(), loaded.get(), &why))
            return Fail(error, "the embedded program cannot be read: " + why);
        program = std::move(loaded);
    }
    if (program) {
        uint64_t hash = 0;
        if (!TraceProgramHash(*program, &hash, error))
            return false;
        impl->programMatches = hash == impl->header.programHash;
        // The table sizes sit outside the content hash: a header that
        // names this program but lies about its sizes would have the
        // program's tables indexed out of range (FindStateEntries,
        // VerifyTrace).
        const TraceHeader &h = impl->header;
        const Program &p = *program;
        if (impl->programMatches &&
            (h.slotCount != p.slots.size() || h.machineCount != p.machines.size() ||
             h.stateCount != p.states.size() ||
             h.transitionCount != p.transitions.size() ||
             h.channelCount != p.channels.size() || h.sourceCount != p.sources.size() ||
             h.tapCount != p.taps.size() || h.sensorCount != p.sensors.size() ||
             h.outputCount != p.outputs.size()))
            return Fail(error, "the trace's table sizes disagree with the program "
                               "its content hash names");
        if (!impl->programMatches && !allowProgramMismatch) {
            char text[160];
            std::snprintf(text, sizeof(text),
                          "the program (content hash %016llx) is not the one the "
                          "trace was recorded with (%016llx)",
                          (unsigned long long)hash,
                          (unsigned long long)impl->header.programHash);
            return Fail(error, text);
        }
    }
    impl->program = std::move(program);
    impl->Scan(headerSize);
    _impl = std::move(impl);
    return true;
}

bool
TraceReader::OpenFile(const std::string &path, std::shared_ptr<const Program> program,
                      std::string *error, bool allowProgramMismatch)
{
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
        return Fail(error, "cannot open " + path);
    std::vector<uint8_t> bytes;
    uint8_t buffer[65536];
    size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
        bytes.insert(bytes.end(), buffer, buffer + got);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed)
        return Fail(error, "reading " + path + " failed");
    return Open(std::move(bytes), std::move(program), error, allowProgramMismatch);
}

const TraceHeader &
TraceReader::GetHeader() const
{
    return _impl->header;
}

const std::shared_ptr<const Program> &
TraceReader::GetProgram() const
{
    return _impl->program;
}

bool
TraceReader::ProgramMatches() const
{
    return _impl->programMatches;
}

bool
TraceReader::IsTruncated() const
{
    return _impl->truncated;
}

const std::string &
TraceReader::GetWarning() const
{
    return _impl->warning;
}

const std::vector<uint8_t> &
TraceReader::GetBytes() const
{
    return _impl->bytes;
}

size_t
TraceReader::GetFrameCount() const
{
    return _impl->frames.size();
}

size_t
TraceReader::GetKeyframeCount() const
{
    return _impl->keyframes.size();
}

uint64_t
TraceReader::GetFirstTick() const
{
    return _impl->frames.empty() ? 0 : _impl->frames.front().tick;
}

uint64_t
TraceReader::GetLastTick() const
{
    return _impl->frames.empty() ? 0 : _impl->frames.back().tick;
}

uint64_t
TraceReader::GetFrameTick(size_t index) const
{
    return index < _impl->frames.size() ? _impl->frames[index].tick : 0;
}

size_t
TraceReader::FindFrame(uint64_t tick) const
{
    const size_t k = _impl->FrameAtOrBefore(tick);
    return k != npos && _impl->frames[k].tick == tick ? k : npos;
}

bool
TraceReader::GetFrame(size_t index, TraceFrame *frame) const
{
    return index < _impl->frames.size() && _impl->Decode(index, frame);
}

bool
TraceReader::Seek(uint64_t tick, TraceState *state) const
{
    const size_t target = FindFrame(tick);
    if (target == npos)
        return false;
    TraceFrame frame;
    for (size_t k = _impl->KeyframeAtOrBefore(target); k <= target; ++k) {
        if (!_impl->Decode(k, &frame))
            return false;
        ApplyFrame(_impl->header, std::move(frame), k, state);
    }
    return true;
}

bool
TraceReader::Step(TraceState *state) const
{
    const size_t next = state->frameIndex + 1;
    if (next >= _impl->frames.size())
        return false;
    TraceFrame frame;
    if (!_impl->Decode(next, &frame))
        return false;
    // A state that is not this reader's previous frame is rebuilt.
    if (!frame.keyframe && (state->slots.size() != _impl->header.slotCount ||
                            state->tick + 1 != frame.tick))
        return Seek(frame.tick, state);
    ApplyFrame(_impl->header, std::move(frame), next, state);
    return true;
}

bool
TraceReader::LastSlotChange(uint32_t slot, uint64_t tick, uint64_t *changedAt) const
{
    if (slot >= _impl->header.slotCount)
        return false;
    const size_t last = _impl->FrameAtOrBefore(tick);
    if (last == npos)
        return false;
    TraceFrame frame;
    Value value;
    uint64_t at = 0;
    for (size_t k = 0; k <= last; ++k) {
        if (!_impl->Decode(k, &frame))
            return false;
        for (const TraceSlotChange &c : frame.slots) {
            if (c.slot != slot)
                continue;
            if (k == 0)
                at = frame.tick;
            else if (c.value != value)
                at = frame.tick;
            value = c.value;
        }
    }
    *changedAt = at;
    return true;
}

std::vector<TraceStateEntry>
TraceReader::FindStateEntries(uint32_t machine, uint32_t state) const
{
    std::vector<TraceStateEntry> entries;
    const TraceHeader &h = _impl->header;
    if (machine >= h.machineCount || state >= h.stateCount)
        return entries;
    const Program *program = _impl->program.get();
    const bool useProgram = program && _impl->programMatches;
    uint32_t active = kNone;
    TraceFrame frame;
    for (size_t k = 0; k < _impl->frames.size(); ++k) {
        if (!_impl->Decode(k, &frame))
            break;
        const uint32_t before = active;
        for (const TraceMachineChange &c : frame.machines)
            if (c.machine == machine)
                active = c.activeState;
        if (k == 0)
            continue;
        bool byTransition = false;
        if (useProgram && program->states[state].machine == machine) {
            for (const uint32_t t : frame.fired) {
                if (program->transitions[t].to == state) {
                    entries.push_back({frame.tick, t});
                    byTransition = true;
                }
            }
        }
        if (!byTransition && !frame.seam && before != state && active == state)
            entries.push_back({frame.tick, kNone});
    }
    return entries;
}

std::vector<TraceEvent>
TraceReader::ListEvents(uint64_t from, uint64_t to) const
{
    std::vector<TraceEvent> events;
    if (from > to || _impl->frames.empty())
        return events;
    auto it = std::lower_bound(
        _impl->frames.begin(), _impl->frames.end(), from,
        [](const FrameRef &f, uint64_t t) { return f.tick < t; });
    TraceFrame frame;
    for (size_t k = size_t(it - _impl->frames.begin());
         k < _impl->frames.size() && _impl->frames[k].tick <= to; ++k) {
        if (!_impl->Decode(k, &frame))
            break;
        for (const HostCall &call : frame.hostCalls)
            if (call.kind == HostCallKind::EmitEvent)
                events.push_back({frame.tick, call});
    }
    return events;
}

bool
TraceReader::Resume(uint64_t tick, Brain *brain, TraceHost *host,
                    std::string *error) const
{
    if (!brain)
        return Fail(error, "Resume needs a brain");
    const size_t target = FindFrame(tick);
    if (target == npos)
        return Fail(error, "the trace has no frame of tick " + std::to_string(tick));
    const size_t key = _impl->KeyframeAtOrBefore(target);
    TraceFrame frame;
    if (!_impl->Decode(key, &frame))
        return Fail(error, "the keyframe of tick " + std::to_string(_impl->frames[key].tick) +
                               " cannot be decoded");
    if (!brain->Restore(frame.snapshot.data(), frame.snapshot.size()))
        return Fail(error, "the brain refuses the keyframe of tick " +
                               std::to_string(frame.tick) +
                               ": it is not of the trace's program and seed");
    size_t skip = frame.carried;
    const bool wasReplaying = host && host->IsReplaying();
    if (host)
        host->SetReplaying(true);
    std::vector<InputEvent> events;
    bool ok = true;
    for (size_t k = key + 1; k <= target; ++k) {
        if (!_impl->Decode(k, &frame)) {
            ok = Fail(error, "the frame of tick " + std::to_string(_impl->frames[k].tick) +
                                 " cannot be decoded");
            break;
        }
        const size_t from = std::min(skip, frame.inputs.size());
        events.assign(frame.inputs.begin() + long(from), frame.inputs.end());
        skip = 0;
        brain->ReplayNextTick(events);
        brain->Tick();
        if (k == target) {
            // What arrived between this tick and its capture.
            _impl->CarriedInputs(k + 1, frame.carried, &events);
            brain->ReplayNextTick(events);
        }
    }
    if (host) {
        host->SetReplaying(wasReplaying);
        host->ClearLog();
    }
    return ok;
}

} // namespace brain
