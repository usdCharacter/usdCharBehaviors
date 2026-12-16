#include "brainTrace/recorder.h"

#include "brainBinary/binary.h"
#include "brainTrace/codec.h"

#include <cmath>
#include <cstring>

namespace brain {

using traceCodec::ByteBuffer;

namespace {

bool
Fail(std::string *error, const std::string &why)
{
    if (error)
        *error = why;
    return false;
}

uint32_t
Bits(float f)
{
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

bool
SameMeta(const SlotMeta &a, const SlotMeta &b)
{
    return a.tick == b.tick && Bits(a.confidence) == Bits(b.confidence) &&
           a.source == b.source;
}

/// The smallest frame record: flags, tick, six counts and the carried
/// count.
constexpr size_t kMinFrameBytes = 1 + 8 + 7 * 4;

} // namespace

// --- TraceHost ------------------------------------------------------------------

TraceHost::TraceHost(Host *inner) : _inner(inner) {}

TraceHost::~TraceHost() = default;

void
TraceHost::SetLog(ByteBuffer *log, uint32_t *count)
{
    _log = log;
    _count = count;
}

void
TraceHost::ClearLog()
{
    if (_log) {
        _log->Clear();
        *_count = 0;
    }
}

bool
TraceHost::SetRigInput(uint32_t input, uint8_t hostKind, const void *data)
{
    const bool ok = _inner ? _inner->SetRigInput(input, hostKind, data) : true;
    if (_log) {
        const size_t n = traceCodec::HostKindBytes(hostKind);
        _log->U8(uint8_t(HostCallKind::SetRigInput));
        _log->U32(input);
        _log->U8(hostKind);
        _log->U8(uint8_t(n));
        _log->Bytes(data, n);
        ++*_count;
    }
    return ok;
}

bool
TraceHost::ResetRigInput(uint32_t input)
{
    const bool ok = _inner ? _inner->ResetRigInput(input) : true;
    if (_log) {
        _log->U8(uint8_t(HostCallKind::ResetRigInput));
        _log->U32(input);
        ++*_count;
    }
    return ok;
}

void
TraceHost::CommitRigInputs()
{
    if (_inner)
        _inner->CommitRigInputs();
    if (_log) {
        _log->U8(uint8_t(HostCallKind::CommitRigInputs));
        ++*_count;
    }
}

bool
TraceHost::QuerySensor(uint32_t sensor, Value *result, float *confidence)
{
    const bool answered =
        !_replaying && _inner && _inner->QuerySensor(sensor, result, confidence);
    if (_log) {
        _log->U8(uint8_t(HostCallKind::QuerySensor));
        _log->U32(sensor);
        if (!answered) {
            _log->U8(uint8_t(SensorAnswerKind::None));
        } else if (uint8_t(result->type) >= kValueTypeCount) {
            _log->U8(uint8_t(SensorAnswerKind::Invalid));
        } else {
            _log->U8(uint8_t(SensorAnswerKind::Value));
            traceCodec::EncodeValue(*_log, *result);
            _log->F32(*confidence);
        }
        ++*_count;
    }
    return answered;
}

void
TraceHost::EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                     size_t payloadCount)
{
    if (_inner)
        _inner->EmitEvent(output, phase, payload, payloadCount);
    if (_log) {
        _log->U8(uint8_t(HostCallKind::EmitEvent));
        _log->U32(output);
        _log->U8(uint8_t(phase));
        _log->U32(uint32_t(payloadCount));
        for (size_t k = 0; k < payloadCount; ++k)
            traceCodec::EncodeValue(*_log, payload[k]);
        ++*_count;
    }
}

void
TraceHost::MoveCapsule(const float velocity[3], float dt)
{
    if (_inner)
        _inner->MoveCapsule(velocity, dt);
    _LogCapsule(kNone, velocity, dt);
}

void
TraceHost::MoveCapsuleOutput(uint32_t output, const float velocity[3], float dt)
{
    if (_inner)
        _inner->MoveCapsuleOutput(output, velocity, dt);
    _LogCapsule(output, velocity, dt);
}

void
TraceHost::_LogCapsule(uint32_t output, const float velocity[3], float dt)
{
    if (_log) {
        _log->U8(uint8_t(HostCallKind::MoveCapsule));
        _log->U32(output);
        _log->F32(velocity[0]);
        _log->F32(velocity[1]);
        _log->F32(velocity[2]);
        _log->F32(dt);
        ++*_count;
    }
}

void
TraceHost::OnDragReleased(uint32_t rigInput, const Value &value, ManipCommit commit)
{
    if (_inner)
        _inner->OnDragReleased(rigInput, value, commit);
    if (_log) {
        _log->U8(uint8_t(HostCallKind::DragReleased));
        _log->U32(rigInput);
        traceCodec::EncodeValue(*_log, value);
        _log->U8(uint8_t(commit));
        ++*_count;
    }
}

// --- outputs --------------------------------------------------------------------

bool
TraceMemoryOutput::Write(const uint8_t *data, size_t size, std::string *error)
{
    (void)error;
    bytes.insert(bytes.end(), data, data + size);
    return true;
}

TraceFileOutput::~TraceFileOutput()
{
    if (_file)
        std::fclose(_file);
}

bool
TraceFileOutput::Open(const std::string &path, std::string *error)
{
    if (_file)
        return Fail(error, "the output is already open on " + _path);
    _file = std::fopen(path.c_str(), "wb");
    if (!_file)
        return Fail(error, "cannot open " + path + " for writing");
    _path = path;
    return true;
}

bool
TraceFileOutput::Close(std::string *error)
{
    if (!_file)
        return true;
    const bool ok = std::fclose(_file) == 0;
    _file = nullptr;
    return ok ? true : Fail(error, "writing " + _path + " failed");
}

bool
TraceFileOutput::Write(const uint8_t *data, size_t size, std::string *error)
{
    if (!_file)
        return Fail(error, "the output is not open");
    if (size && std::fwrite(data, 1, size, _file) != size)
        return Fail(error, "writing " + _path + " failed");
    return true;
}

bool
TraceFileOutput::Flush(std::string *error)
{
    if (_file && std::fflush(_file) != 0)
        return Fail(error, "writing " + _path + " failed");
    return true;
}

// --- TraceRecorder --------------------------------------------------------------

TraceRecorder::TraceRecorder()
    : _frame(std::make_unique<ByteBuffer>()), _calls(std::make_unique<ByteBuffer>())
{
}

TraceRecorder::~TraceRecorder()
{
    Detach();
}

bool
TraceRecorder::Attach(Brain *brain, TraceHost *host, const TraceOptions &options,
                      std::string *error)
{
    if (_brain)
        return Fail(error, "the recorder is already attached");
    if (!brain || !host)
        return Fail(error, "Attach needs a brain and its TraceHost");
    if (options.keyframeInterval == 0)
        return Fail(error, "the keyframe interval must be at least 1");
    if (options.ringBytes < 1024)
        return Fail(error, "the ring must hold at least 1024 bytes");
    if (!(options.ringSeconds >= 0) || options.ringSeconds > 1e9)
        return Fail(error, "ringSeconds must be 0 or a positive number of seconds");
    if (_stream)
        return Fail(error, "finish the stream of the previous recording first");

    const Program &program = brain->GetProgram();
    std::vector<uint8_t> programBytes;
    if (!WriteProgram(program, &programBytes, error))
        return false;
    const uint64_t seed = options.useSeed ? options.seed : program.seed;

    // The brain cannot say its seed; a brain of that seed takes its
    // snapshot, a brain of another refuses it.
    {
        std::vector<uint8_t> state(brain->Snapshot(nullptr, 0));
        brain->Snapshot(state.data(), state.size());
        std::string why;
        std::unique_ptr<Brain> probe = Brain::Create(
            std::make_shared<const Program>(program), nullptr, seed, &why);
        if (!probe)
            return Fail(error, "cannot create a brain of the program: " + why);
        if (!probe->Restore(state.data(), state.size()))
            return Fail(error, "the brain was not created with seed " +
                                   std::to_string(seed) +
                                   "; set TraceOptions::useSeed and seed");
    }

    _options = options;
    _header = TraceHeader();
    _header.keyframeInterval = options.keyframeInterval;
    _header.programHash = TraceFnv1a64(programBytes.data(), programBytes.size());
    _header.tickRate = program.tickRate;
    _header.seed = seed;
    _header.slotCount = uint32_t(program.slots.size());
    _header.machineCount = uint32_t(program.machines.size());
    _header.stateCount = uint32_t(program.states.size());
    _header.transitionCount = uint32_t(program.transitions.size());
    _header.channelCount = uint32_t(program.channels.size());
    _header.sourceCount = uint32_t(program.sources.size());
    _header.tapCount = uint32_t(program.taps.size());
    _header.sensorCount = uint32_t(program.sensors.size());
    _header.outputCount = uint32_t(program.outputs.size());
    if (options.embedProgram)
        _header.embeddedProgram = programBytes;

    _slots.assign(program.slots.size(), Value());
    _meta.assign(program.slots.size(), SlotMeta());
    _active.assign(program.machines.size(), kNone);
    _blending.assign(program.machines.size(), 0);
    _outChannels.clear();
    for (size_t c = 0; c < program.channels.size(); ++c)
        if (program.channels[c].direction == ChannelDirection::Out)
            _outChannels.push_back(uint32_t(c));
    _outs.assign(_outChannels.size(), Value());

    // The ring. A frame is at least kMinFrameBytes, so the arena never
    // holds more frames than this.
    _ringTicks = 0;
    size_t maxFrames = options.ringBytes / kMinFrameBytes + 2;
    if (options.ringSeconds > 0) {
        _ringTicks = uint64_t(std::ceil(options.ringSeconds * program.tickRate));
        if (_ringTicks == 0)
            _ringTicks = 1;
        const uint64_t byTime = _ringTicks + options.keyframeInterval + 2;
        if (byTime < maxFrames)
            maxFrames = size_t(byTime);
    }
    _arena.assign(options.ringBytes, 0);
    _records.assign(maxFrames, FrameRecord());
    _head = _first = _count = _ringUsed = _keyframesInRing = 0;
    _nextSequence = 0;
    _dropped = 0;
    _streamSkipped = 0;

    _haveFrame = false;
    _forceKeyframe = false;
    _forceSeam = false;
    _inputs.clear();
    _carry.clear();
    _calls->Clear();
    _callCount = 0;

    _brain = brain;
    _host = host;
    _brain->SetRecording(true);
    _brain->ClearRecording();
    _host->SetLog(_calls.get(), &_callCount);
    _Capture(true);
    if (_count == 0) {
        Detach();
        return Fail(error, "the ring (" + std::to_string(options.ringBytes) +
                               " bytes) cannot hold one keyframe");
    }
    return true;
}

void
TraceRecorder::Detach()
{
    if (!_brain)
        return;
    _host->SetLog(nullptr, nullptr);
    _brain->SetRecording(false);
    _brain->ClearRecording();
    _brain = nullptr;
    _host = nullptr;
}

void
TraceRecorder::NoteRestore()
{
    _forceSeam = true;
    _carry.clear();
    if (_brain)
        _brain->ClearRecording();
}

void
TraceRecorder::Tick()
{
    if (!_brain)
        return;
    _brain->Tick();
    _Capture(false);
}

void
TraceRecorder::CaptureFrame()
{
    if (_brain)
        _Capture(false);
}

void
TraceRecorder::_TakeInputs(uint64_t tick)
{
    _inputs.clear();
    for (const InputEvent &e : _carry)
        if (e.tick == tick)
            _inputs.push_back(e);
    _carry.clear();
    for (const InputEvent &e : _brain->GetRecording()) {
        if (e.tick == tick)
            _inputs.push_back(e);
        else if (e.tick == tick + 1)
            _carry.push_back(e);
    }
    _brain->ClearRecording();
}

void
TraceRecorder::_Capture(bool first)
{
    const uint64_t tick = _brain->GetTick();
    bool seam = first || _forceSeam || !_haveFrame;
    if (_haveFrame && tick != _lastTick + 1) {
        seam = true;
        if (tick <= _lastTick)
            _DropFramesFrom(tick);
    }
    const bool keyframe =
        seam || _forceKeyframe || tick % _options.keyframeInterval == 0;
    _TakeInputs(tick);

    _EncodeFrame(tick, keyframe, seam);
    size_t at = 0;
    bool stored = _Insert(_frame->Size(), keyframe, &at);
    bool storedKeyframe = keyframe;
    if (!stored && !keyframe) {
        // The ring cannot keep the group this frame continues: start a new
        // one with it.
        _EncodeFrame(tick, true, false);
        stored = _Insert(_frame->Size(), true, &at);
        storedKeyframe = true;
    }
    if (stored) {
        std::memcpy(_arena.data() + at, _frame->Data(), _frame->Size());
        FrameRecord &r = _records[(_first + _count) % _records.size()];
        r.offset = at;
        r.size = uint32_t(_frame->Size());
        r.tick = tick;
        r.sequence = _nextSequence++;
        r.keyframe = storedKeyframe;
        ++_count;
        _ringUsed += r.size;
        _head = at + r.size;
        if (storedKeyframe)
            ++_keyframesInRing;
        _forceSeam = false;
    } else {
        // Larger than the ring: lost, and the next frame starts afresh.
        ++_dropped;
        ++_nextSequence;
        _forceSeam = true;
    }
    _forceKeyframe = false;
    _CommitState();
    _haveFrame = true;
    _lastTick = tick;
    _calls->Clear();
    _callCount = 0;

    // "The last N seconds": drop the oldest group while the rest still
    // cover the span.
    if (_ringTicks > 0) {
        while (_keyframesInRing > 1) {
            size_t second = 1;
            while (second < _count && !_Record(second).keyframe)
                ++second;
            const uint64_t newest = _Record(_count - 1).tick;
            if (newest - _Record(second).tick + 1 < _ringTicks)
                break;
            _EvictOldestGroup();
        }
    }
}

void
TraceRecorder::_EncodeFrame(uint64_t tick, bool keyframe, bool seam)
{
    ByteBuffer &out = *_frame;
    out.Clear();
    out.U8(uint8_t((keyframe ? traceCodec::kFrameKeyframe : 0) |
                   (seam ? traceCodec::kFrameSeam : 0)));
    out.U64(tick);

    size_t countAt = out.Size();
    uint32_t count = 0;
    out.U32(0);
    for (uint32_t s = 0; s < _slots.size(); ++s) {
        const Value &v = _brain->GetSlot(s);
        const SlotMeta meta = _brain->GetSlotMeta(s);
        if (!keyframe && v == _slots[s] && SameMeta(meta, _meta[s]))
            continue;
        out.U32(s);
        traceCodec::EncodeValue(out, v);
        out.U64(meta.tick);
        out.F32(meta.confidence);
        out.U32(meta.source);
        ++count;
    }
    out.PatchU32(countAt, count);

    countAt = out.Size();
    count = 0;
    out.U32(0);
    for (uint32_t m = 0; m < _active.size(); ++m) {
        const uint32_t state = _brain->GetActiveState(m);
        const uint8_t blending = _brain->IsBlending(m) ? 1 : 0;
        if (!keyframe && state == _active[m] && blending == _blending[m])
            continue;
        out.U32(m);
        out.U32(state);
        out.U8(blending);
        ++count;
    }
    out.PatchU32(countAt, count);

    countAt = out.Size();
    count = 0;
    out.U32(0);
    for (size_t k = 0; k < _outChannels.size(); ++k) {
        Value v;
        if (!_brain->GetOutChannel(_outChannels[k], &v))
            continue;
        if (!keyframe && v == _outs[k])
            continue;
        out.U32(_outChannels[k]);
        traceCodec::EncodeValue(out, v);
        ++count;
    }
    out.PatchU32(countAt, count);

    const std::vector<uint32_t> &fired = _brain->GetFiredTransitions();
    out.U32(uint32_t(fired.size()));
    for (const uint32_t t : fired)
        out.U32(t);

    out.U32(uint32_t(_inputs.size()));
    for (const InputEvent &e : _inputs)
        traceCodec::EncodeInput(out, e);

    // A seam frame follows a tick that was not captured (or is the
    // first): the log may hold calls of several ticks, so it keeps none.
    if (seam) {
        out.U32(0);
    } else {
        out.U32(_callCount);
        out.Bytes(_calls->Data(), _calls->Size());
    }

    out.U32(uint32_t(_carry.size()));
    if (keyframe) {
        size_t size = _brain->Snapshot(_snapshot.data(), _snapshot.size());
        if (size > _snapshot.size()) {
            _snapshot.resize(size + size / 2);
            size = _brain->Snapshot(_snapshot.data(), _snapshot.size());
        }
        out.U32(uint32_t(size));
        out.Bytes(_snapshot.data(), size);
    }
}

void
TraceRecorder::_CommitState()
{
    for (uint32_t s = 0; s < _slots.size(); ++s) {
        _slots[s] = _brain->GetSlot(s);
        _meta[s] = _brain->GetSlotMeta(s);
    }
    for (uint32_t m = 0; m < _active.size(); ++m) {
        _active[m] = _brain->GetActiveState(m);
        _blending[m] = _brain->IsBlending(m) ? 1 : 0;
    }
    for (size_t k = 0; k < _outChannels.size(); ++k) {
        Value v;
        if (_brain->GetOutChannel(_outChannels[k], &v))
            _outs[k] = v;
    }
}

const TraceRecorder::FrameRecord &
TraceRecorder::_Record(size_t k) const
{
    return _records[(_first + k) % _records.size()];
}

bool
TraceRecorder::_Fits(size_t size, size_t *at) const
{
    const size_t capacity = _arena.size();
    if (_count == 0) {
        *at = 0;
        return size <= capacity;
    }
    const size_t oldest = _Record(0).offset;
    if (_head > oldest) {
        if (size <= capacity - _head) {
            *at = _head;
            return true;
        }
        if (size <= oldest) {
            *at = 0;
            return true;
        }
        return false;
    }
    if (size <= oldest - _head) {
        *at = _head;
        return true;
    }
    return false;
}

void
TraceRecorder::_EvictOldestGroup()
{
    if (_count == 0)
        return;
    do {
        const FrameRecord &r = _records[_first];
        _ringUsed -= r.size;
        if (r.keyframe)
            --_keyframesInRing;
        _first = (_first + 1) % _records.size();
        --_count;
    } while (_count > 0 && !_records[_first].keyframe);
    if (_count == 0)
        _head = _first = 0;
}

void
TraceRecorder::_DropFramesFrom(uint64_t tick)
{
    while (_count > 0 && _Record(_count - 1).tick >= tick) {
        const FrameRecord &r = _Record(_count - 1);
        _ringUsed -= r.size;
        if (r.keyframe)
            --_keyframesInRing;
        --_count;
    }
    if (_count == 0) {
        _head = _first = 0;
    } else {
        const FrameRecord &last = _Record(_count - 1);
        _head = last.offset + last.size;
    }
}

bool
TraceRecorder::_Insert(size_t size, bool keyframe, size_t *at)
{
    if (size > _arena.size())
        return false;
    if (_count == 0 && !keyframe)
        return false;
    while (_count == _records.size() || !_Fits(size, at)) {
        // A delta frame needs the group it continues.
        if (!keyframe && _keyframesInRing <= 1)
            return false;
        _EvictOldestGroup();
    }
    return true;
}

size_t
TraceRecorder::_GroupEnd(size_t first) const
{
    size_t end = first + 1;
    while (end < _count && !_Record(end).keyframe)
        ++end;
    return end;
}

size_t
TraceRecorder::GetRingFrameCount() const
{
    return _count;
}

uint64_t
TraceRecorder::GetRingFirstTick() const
{
    return _count ? _Record(0).tick : 0;
}

uint64_t
TraceRecorder::GetRingLastTick() const
{
    return _count ? _Record(_count - 1).tick : 0;
}

size_t
TraceRecorder::GetRingBytesUsed() const
{
    return _ringUsed;
}

bool
TraceRecorder::_WriteGroup(TraceOutput *out, size_t first, size_t end, bool seam,
                           uint64_t *offset, std::vector<uint64_t> *index,
                           std::string *error) const
{
    ByteBuffer frames;
    for (size_t k = first; k < end; ++k) {
        const FrameRecord &r = _Record(k);
        const size_t at = frames.Size();
        frames.Bytes(_arena.data() + r.offset, r.size);
        if (k == first && seam)
            frames.Data()[at] |= traceCodec::kFrameSeam;
    }
    ByteBuffer chunk;
    traceCodec::EncodeChunk(chunk, _Record(first).tick, uint32_t(end - first),
                            frames.Data(), frames.Size());
    if (!out->Write(chunk.Data(), chunk.Size(), error) || !out->Flush(error))
        return false;
    index->push_back(_Record(first).tick);
    index->push_back(*offset);
    index->push_back(end - first);
    *offset += chunk.Size();
    return true;
}

namespace {

bool
WriteIndex(TraceOutput *out, const std::vector<uint64_t> &index, uint64_t offset,
           std::string *error)
{
    std::vector<traceCodec::IndexEntry> entries(index.size() / 3);
    for (size_t k = 0; k < entries.size(); ++k) {
        entries[k].firstTick = index[3 * k];
        entries[k].offset = index[3 * k + 1];
        entries[k].frameCount = uint32_t(index[3 * k + 2]);
    }
    ByteBuffer bytes;
    traceCodec::EncodeIndexAndTrailer(bytes, entries, offset);
    return out->Write(bytes.Data(), bytes.Size(), error) && out->Flush(error);
}

} // namespace

bool
TraceRecorder::SaveRing(TraceOutput *out, std::string *error) const
{
    if (!out)
        return Fail(error, "SaveRing needs an output");
    if (_count == 0)
        return Fail(error, "nothing was recorded");
    ByteBuffer header;
    traceCodec::EncodeHeader(header, _header);
    if (!out->Write(header.Data(), header.Size(), error))
        return false;
    uint64_t offset = header.Size();
    std::vector<uint64_t> index;
    for (size_t first = 0; first < _count;) {
        const size_t end = _GroupEnd(first);
        if (!_WriteGroup(out, first, end, first == 0, &offset, &index, error))
            return false;
        first = end;
    }
    return WriteIndex(out, index, offset, error);
}

bool
TraceRecorder::StartStream(TraceOutput *out, std::string *error)
{
    if (_stream)
        return Fail(error, "a stream is already open");
    if (!out)
        return Fail(error, "StartStream needs an output");
    if (_count == 0)
        return Fail(error, "attach the recorder before streaming");
    ByteBuffer header;
    traceCodec::EncodeHeader(header, _header);
    if (!out->Write(header.Data(), header.Size(), error) || !out->Flush(error))
        return false;
    _stream = out;
    _streamOffset = header.Size();
    _streamNextSequence = _Record(0).sequence;
    _streamLastTick = 0;
    _streamWroteFrame = false;
    _streamGap = false;
    _streamIndex.clear();
    return _DrainGroups(false, error);
}

bool
TraceRecorder::Drain(std::string *error)
{
    if (!_stream)
        return Fail(error, "no stream is open");
    return _DrainGroups(false, error);
}

bool
TraceRecorder::FinishStream(std::string *error)
{
    if (!_stream)
        return Fail(error, "no stream is open");
    TraceOutput *out = _stream;
    const bool ok = _DrainGroups(true, error) &&
                    WriteIndex(out, _streamIndex, _streamOffset, error);
    _stream = nullptr;
    _streamIndex.clear();
    return ok;
}

bool
TraceRecorder::_DrainGroups(bool finishing, std::string *error)
{
    size_t k = 0;
    while (k < _count && _Record(k).sequence < _streamNextSequence)
        ++k;
    if (k < _count && _Record(k).sequence > _streamNextSequence) {
        // The ring dropped frames the stream had not written.
        _streamSkipped += _Record(k).sequence - _streamNextSequence;
        _streamGap = true;
    }
    while (k < _count && !_Record(k).keyframe) {
        ++_streamSkipped;
        _streamGap = true;
        _streamNextSequence = _Record(k).sequence + 1;
        ++k;
    }
    while (k < _count) {
        const size_t end = _GroupEnd(k);
        if (end == _count && !finishing)
            break;
        if (_streamWroteFrame && _Record(k).tick <= _streamLastTick) {
            // A rollback went back over frames already in the file.
            _streamSkipped += end - k;
            _streamGap = true;
        } else {
            if (!_WriteGroup(_stream, k, end, _streamGap || !_streamWroteFrame,
                             &_streamOffset, &_streamIndex, error))
                return false;
            _streamWroteFrame = true;
            _streamGap = false;
            _streamLastTick = _Record(end - 1).tick;
        }
        _streamNextSequence = _Record(end - 1).sequence + 1;
        k = end;
    }
    return true;
}

} // namespace brain
