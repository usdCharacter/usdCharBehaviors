#include "brainTrace/codec.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>

namespace brain {

namespace {

uint32_t
FloatBits(float f)
{
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

float
BitsFloat(uint32_t bits)
{
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

bool
Fail(std::string *error, const std::string &why)
{
    if (error)
        *error = why;
    return false;
}

std::string
Hex(const uint8_t *bytes, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string text = "0x";
    for (size_t k = 0; k < size; ++k) {
        text += digits[bytes[k] >> 4];
        text += digits[bytes[k] & 15];
    }
    return text;
}

std::string
FloatText(float f)
{
    char text[48];
    if (std::isnan(f))
        std::snprintf(text, sizeof(text), "nan(0x%08" PRIx32 ")", FloatBits(f));
    else
        std::snprintf(text, sizeof(text), "%.9g", double(f));
    return text;
}

/// A host element as text: its components for the kinds the brain
/// writes, read from the bytes as little-endian.
std::string
HostDataText(uint8_t hostKind, const uint8_t *data, size_t size)
{
    std::string text;
    const auto f64 = [&](size_t k) {
        uint64_t bits = 0;
        for (int b = 7; b >= 0; --b)
            bits = (bits << 8) | data[k * 8 + size_t(b)];
        double d;
        std::memcpy(&d, &bits, 8);
        char buf[48];
        if (std::isnan(d))
            std::snprintf(buf, sizeof(buf), "nan(0x%016" PRIx64 ")", bits);
        else
            std::snprintf(buf, sizeof(buf), "%.17g", d);
        return std::string(buf);
    };
    const auto f32 = [&](size_t k) {
        uint32_t bits = 0;
        for (int b = 3; b >= 0; --b)
            bits = (bits << 8) | data[k * 4 + size_t(b)];
        return FloatText(BitsFloat(bits));
    };
    const size_t expected = traceCodec::HostKindBytes(hostKind);
    if (expected == 0 || size != expected)
        return Hex(data, size);
    switch (hostKind) {
    case kHostKindDouble:
        return f64(0);
    case kHostKindFloat:
        return f32(0);
    case kHostKindBool:
        return std::to_string(unsigned(data[0]));
    case kHostKindInt: {
        uint32_t bits = 0;
        for (int b = 3; b >= 0; --b)
            bits = (bits << 8) | data[size_t(b)];
        return std::to_string(int32_t(bits));
    }
    case kHostKindVec3d:
        return f64(0) + " " + f64(1) + " " + f64(2);
    case kHostKindVec3f:
        return f32(0) + " " + f32(1) + " " + f32(2);
    case kHostKindMatrix4d:
        for (size_t k = 0; k < 16; ++k)
            text += (k ? " " : "") + f64(k);
        return text;
    default:
        return Hex(data, size);
    }
}

} // namespace

const char *
HostCallKindName(HostCallKind kind)
{
    static const char *const names[kHostCallKindCount] = {
        "set", "reset", "commit", "query", "event", "capsule", "released"};
    return uint8_t(kind) < kHostCallKindCount ? names[uint8_t(kind)] : "unknown";
}

const char *
InputEventKindName(InputEvent::Kind kind)
{
    switch (kind) {
    case InputEvent::Kind::Input: return "push";
    case InputEvent::Kind::Drag: return "drag";
    case InputEvent::Kind::Tap: return "tap";
    case InputEvent::Kind::SensorAnswer: return "sensor";
    case InputEvent::Kind::SourceEnabled: return "enable";
    case InputEvent::Kind::Held: return "held";
    }
    return "unknown";
}

bool
operator==(const HostCall &a, const HostCall &b)
{
    if (a.kind != b.kind || a.index != b.index)
        return false;
    switch (a.kind) {
    case HostCallKind::SetRigInput:
        return a.hostKind == b.hostKind && a.byteCount == b.byteCount &&
               std::memcmp(a.data, b.data, a.byteCount) == 0;
    case HostCallKind::ResetRigInput:
    case HostCallKind::CommitRigInputs:
        return true;
    case HostCallKind::QuerySensor:
        if (a.answered != b.answered)
            return false;
        return a.answered != uint8_t(SensorAnswerKind::Value) ||
               (a.value == b.value &&
                FloatBits(a.confidence) == FloatBits(b.confidence));
    case HostCallKind::EmitEvent:
        return a.phase == b.phase && a.payload == b.payload;
    case HostCallKind::MoveCapsule:
        return std::memcmp(a.velocity, b.velocity, sizeof(a.velocity)) == 0 &&
               FloatBits(a.dt) == FloatBits(b.dt);
    case HostCallKind::DragReleased:
        return a.phase == b.phase && a.value == b.value;
    }
    return false;
}

std::string
FormatTraceValue(const Value &value)
{
    if (uint8_t(value.type) >= kValueTypeCount)
        return "invalid";
    std::string text = ValueTypeName(value.type);
    const int floats = ValueTypeFloatCount(value.type);
    if (floats == 0)
        return text + " " + std::to_string(value.i);
    for (int k = 0; k < floats; ++k)
        text += " " + FloatText(value.f[k]);
    return text;
}

std::string
FormatHostCall(const HostCall &call)
{
    std::string text = HostCallKindName(call.kind);
    switch (call.kind) {
    case HostCallKind::SetRigInput:
        text += " " + std::to_string(call.index) + " " +
                HostKindName(call.hostKind) + " " +
                HostDataText(call.hostKind, call.data, call.byteCount);
        break;
    case HostCallKind::ResetRigInput:
        text += " " + std::to_string(call.index);
        break;
    case HostCallKind::CommitRigInputs:
        break;
    case HostCallKind::QuerySensor:
        text += " " + std::to_string(call.index);
        if (call.answered == uint8_t(SensorAnswerKind::Value))
            text += " -> " + FormatTraceValue(call.value) + " confidence " +
                    FloatText(call.confidence);
        else if (call.answered == uint8_t(SensorAnswerKind::Invalid))
            text += " -> invalid";
        else
            text += " -> none";
        break;
    case HostCallKind::EmitEvent:
        text += " " + std::to_string(call.index);
        text += call.phase == uint8_t(EventPhase::Open)    ? " open"
                : call.phase == uint8_t(EventPhase::Close) ? " close"
                                                           : " fire";
        for (const Value &v : call.payload)
            text += " [" + FormatTraceValue(v) + "]";
        break;
    case HostCallKind::MoveCapsule:
        text += " " + (call.index == kNone ? std::string("-") : std::to_string(call.index)) +
                " " + FloatText(call.velocity[0]) + " " +
                FloatText(call.velocity[1]) + " " + FloatText(call.velocity[2]) +
                " dt " + FloatText(call.dt);
        break;
    case HostCallKind::DragReleased:
        text += " " + std::to_string(call.index) + " " +
                FormatTraceValue(call.value) + " commit " +
                std::to_string(unsigned(call.phase));
        break;
    }
    return text;
}

std::string
FormatInputEvent(const InputEvent &event)
{
    std::string text = InputEventKindName(event.kind);
    text += " " + std::to_string(event.index);
    switch (event.kind) {
    case InputEvent::Kind::Input:
        text += " " + FormatTraceValue(event.value) + " source " +
                std::to_string(event.source);
        break;
    case InputEvent::Kind::Drag:
        text += event.source ? " hold " + FormatTraceValue(event.value)
                             : std::string(" release");
        break;
    case InputEvent::Kind::Tap:
    case InputEvent::Kind::SensorAnswer:
        text += " " + FormatTraceValue(event.value) + " confidence " +
                FloatText(event.confidence);
        break;
    case InputEvent::Kind::SourceEnabled:
        text += event.source ? " on" : " off";
        break;
    case InputEvent::Kind::Held:
        text += event.source ? " hold" : " release";
        break;
    }
    return text;
}

uint64_t
TraceFnv1a64(const uint8_t *bytes, size_t size)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (size_t k = 0; k < size; ++k)
        hash = (hash ^ bytes[k]) * 0x100000001b3ull;
    return hash;
}

bool
TraceProgramHash(const Program &program, uint64_t *hash, std::string *error)
{
    std::vector<uint8_t> bytes;
    if (!WriteProgram(program, &bytes, error))
        return false;
    *hash = TraceFnv1a64(bytes.data(), bytes.size());
    return true;
}

namespace traceCodec {

size_t
HostKindBytes(uint8_t hostKind)
{
    switch (hostKind) {
    case kHostKindDouble: return 8;
    case kHostKindFloat: return 4;
    case kHostKindBool: return 1;
    case kHostKindInt: return 4;
    case kHostKindMatrix4d: return 128;
    case kHostKindVec3d: return 24;
    case kHostKindVec3f: return 12;
    default: return 0;
    }
}

// --- ByteBuffer ---------------------------------------------------------------

void
ByteBuffer::Reserve(size_t bytes)
{
    if (_bytes.size() < bytes)
        _bytes.resize(bytes);
}

uint8_t *
ByteBuffer::Grow(size_t n)
{
    if (_bytes.size() - _size < n) {
        size_t capacity = _bytes.size() < 256 ? 256 : _bytes.size();
        while (capacity - _size < n)
            capacity *= 2;
        _bytes.resize(capacity);
    }
    uint8_t *at = _bytes.data() + _size;
    _size += n;
    return at;
}

void
ByteBuffer::Bytes(const void *data, size_t n)
{
    if (n)
        std::memcpy(Grow(n), data, n);
}

void
ByteBuffer::U8(uint8_t v)
{
    *Grow(1) = v;
}

void
ByteBuffer::U32(uint32_t v)
{
    uint8_t *at = Grow(4);
    for (int k = 0; k < 4; ++k)
        at[k] = uint8_t(v >> (8 * k));
}

void
ByteBuffer::U64(uint64_t v)
{
    uint8_t *at = Grow(8);
    for (int k = 0; k < 8; ++k)
        at[k] = uint8_t(v >> (8 * k));
}

void
ByteBuffer::F32(float v)
{
    U32(FloatBits(v));
}

void
ByteBuffer::F64(double v)
{
    uint64_t bits;
    std::memcpy(&bits, &v, 8);
    U64(bits);
}

void
ByteBuffer::PatchU32(size_t offset, uint32_t v)
{
    for (int k = 0; k < 4; ++k)
        _bytes[offset + size_t(k)] = uint8_t(v >> (8 * k));
}

void
ByteBuffer::Truncate(size_t size)
{
    if (size < _size)
        _size = size;
}

// --- ByteReader ---------------------------------------------------------------

const uint8_t *
ByteReader::Take(size_t n)
{
    if (_failed || _size - _pos < n) {
        _failed = true;
        return nullptr;
    }
    const uint8_t *at = _data + _pos;
    _pos += n;
    return at;
}

uint8_t
ByteReader::U8()
{
    const uint8_t *at = Take(1);
    return at ? at[0] : 0;
}

uint32_t
ByteReader::U32()
{
    const uint8_t *at = Take(4);
    if (!at)
        return 0;
    uint32_t v = 0;
    for (int k = 3; k >= 0; --k)
        v = (v << 8) | at[k];
    return v;
}

uint64_t
ByteReader::U64()
{
    const uint8_t *at = Take(8);
    if (!at)
        return 0;
    uint64_t v = 0;
    for (int k = 7; k >= 0; --k)
        v = (v << 8) | at[k];
    return v;
}

float
ByteReader::F32()
{
    return BitsFloat(U32());
}

double
ByteReader::F64()
{
    const uint64_t bits = U64();
    double d;
    std::memcpy(&d, &bits, 8);
    return d;
}

bool
ByteReader::Bytes(void *out, size_t n)
{
    const uint8_t *at = Take(n);
    if (!at)
        return false;
    if (n)
        std::memcpy(out, at, n);
    return true;
}

// --- values, inputs, host calls ----------------------------------------------

void
EncodeValue(ByteBuffer &out, const Value &value)
{
    out.U8(uint8_t(value.type));
    const int floats = ValueTypeFloatCount(value.type);
    if (floats == 0) {
        out.U32(uint32_t(value.i));
        return;
    }
    for (int k = 0; k < floats; ++k)
        out.F32(value.f[k]);
}

bool
DecodeValue(ByteReader &in, Value *value)
{
    const uint8_t type = in.U8();
    if (in.Failed() || type >= kValueTypeCount) {
        in.Fail();
        return false;
    }
    Value v;
    v.type = ValueType(type);
    const int floats = ValueTypeFloatCount(v.type);
    if (floats == 0)
        v.i = int32_t(in.U32());
    for (int k = 0; k < floats; ++k)
        v.f[k] = in.F32();
    if (in.Failed())
        return false;
    *value = v;
    return true;
}

void
EncodeInput(ByteBuffer &out, const InputEvent &event)
{
    out.U8(uint8_t(event.kind));
    out.U32(event.index);
    out.U32(event.source);
    out.F32(event.confidence);
    EncodeValue(out, event.value);
}

bool
DecodeInput(ByteReader &in, uint64_t tick, InputEvent *event, std::string *error)
{
    const uint8_t kind = in.U8();
    event->tick = tick;
    event->index = in.U32();
    event->source = in.U32();
    event->confidence = in.F32();
    if (!DecodeValue(in, &event->value))
        return Fail(error, "an input event is cut short or has a bad value type");
    if (kind > uint8_t(InputEvent::Kind::Held))
        return Fail(error, "an input event has unknown kind " +
                               std::to_string(unsigned(kind)));
    event->kind = InputEvent::Kind(kind);
    return true;
}

void
EncodeHostCall(ByteBuffer &out, const HostCall &call)
{
    out.U8(uint8_t(call.kind));
    switch (call.kind) {
    case HostCallKind::SetRigInput:
        out.U32(call.index);
        out.U8(call.hostKind);
        out.U8(call.byteCount);
        out.Bytes(call.data, call.byteCount);
        break;
    case HostCallKind::ResetRigInput:
        out.U32(call.index);
        break;
    case HostCallKind::CommitRigInputs:
        break;
    case HostCallKind::QuerySensor:
        out.U32(call.index);
        out.U8(call.answered);
        if (call.answered == uint8_t(SensorAnswerKind::Value)) {
            EncodeValue(out, call.value);
            out.F32(call.confidence);
        }
        break;
    case HostCallKind::EmitEvent:
        out.U32(call.index);
        out.U8(call.phase);
        out.U32(uint32_t(call.payload.size()));
        for (const Value &v : call.payload)
            EncodeValue(out, v);
        break;
    case HostCallKind::MoveCapsule:
        out.U32(call.index);
        out.F32(call.velocity[0]);
        out.F32(call.velocity[1]);
        out.F32(call.velocity[2]);
        out.F32(call.dt);
        break;
    case HostCallKind::DragReleased:
        out.U32(call.index);
        EncodeValue(out, call.value);
        out.U8(call.phase);
        break;
    }
}

bool
DecodeHostCall(ByteReader &in, HostCall *call, std::string *error)
{
    const uint8_t kind = in.U8();
    if (in.Failed())
        return Fail(error, "a host call is cut short");
    if (kind >= kHostCallKindCount)
        return Fail(error, "a host call has unknown kind " +
                               std::to_string(unsigned(kind)));
    *call = HostCall();
    call->kind = HostCallKind(kind);
    switch (call->kind) {
    case HostCallKind::SetRigInput:
        call->index = in.U32();
        call->hostKind = in.U8();
        call->byteCount = in.U8();
        if (!in.Failed() && call->byteCount != HostKindBytes(call->hostKind))
            return Fail(error, "a rig write of host kind " +
                                   std::to_string(unsigned(call->hostKind)) +
                                   " carries " +
                                   std::to_string(unsigned(call->byteCount)) +
                                   " bytes");
        in.Bytes(call->data, call->byteCount);
        break;
    case HostCallKind::ResetRigInput:
        call->index = in.U32();
        break;
    case HostCallKind::CommitRigInputs:
        break;
    case HostCallKind::QuerySensor:
        call->index = in.U32();
        call->answered = in.U8();
        if (call->answered > uint8_t(SensorAnswerKind::Invalid))
            return Fail(error, "a sensor query has an unknown answer kind");
        if (call->answered == uint8_t(SensorAnswerKind::Value)) {
            if (!DecodeValue(in, &call->value))
                return Fail(error, "a sensor answer is cut short or has a bad "
                                   "value type");
            call->confidence = in.F32();
        }
        break;
    case HostCallKind::EmitEvent: {
        call->index = in.U32();
        call->phase = in.U8();
        if (call->phase > uint8_t(EventPhase::Close))
            return Fail(error, "an event has an unknown phase");
        const uint32_t count = in.U32();
        // Every encoded value takes at least 5 bytes: the count cannot ask
        // for more values than the bytes left could hold.
        if (in.Failed() || count > in.Remaining() / 5)
            return Fail(error, "an event's payload count exceeds the bytes left");
        call->payload.resize(count);
        for (Value &v : call->payload)
            if (!DecodeValue(in, &v))
                return Fail(error, "an event payload value is cut short or "
                                   "has a bad value type");
        break;
    }
    case HostCallKind::MoveCapsule:
        call->index = in.U32();
        call->velocity[0] = in.F32();
        call->velocity[1] = in.F32();
        call->velocity[2] = in.F32();
        call->dt = in.F32();
        break;
    case HostCallKind::DragReleased:
        call->index = in.U32();
        if (!DecodeValue(in, &call->value))
            return Fail(error, "a drag release value is cut short or has a "
                               "bad value type");
        call->phase = in.U8();
        if (call->phase > uint8_t(ManipCommit::Layer))
            return Fail(error, "a drag release has an unknown commit");
        break;
    }
    if (in.Failed())
        return Fail(error, "a host call is cut short");
    return true;
}

// --- frames -------------------------------------------------------------------

void
EncodeFrame(ByteBuffer &out, const TraceFrame &frame)
{
    out.U8(uint8_t((frame.keyframe ? kFrameKeyframe : 0) |
                   (frame.seam ? kFrameSeam : 0)));
    out.U64(frame.tick);
    out.U32(uint32_t(frame.slots.size()));
    for (const TraceSlotChange &c : frame.slots) {
        out.U32(c.slot);
        EncodeValue(out, c.value);
        out.U64(c.meta.tick);
        out.F32(c.meta.confidence);
        out.U32(c.meta.source);
    }
    out.U32(uint32_t(frame.machines.size()));
    for (const TraceMachineChange &c : frame.machines) {
        out.U32(c.machine);
        out.U32(c.activeState);
        out.U8(c.blending ? 1 : 0);
    }
    out.U32(uint32_t(frame.outs.size()));
    for (const TraceOutChange &c : frame.outs) {
        out.U32(c.channel);
        EncodeValue(out, c.value);
    }
    out.U32(uint32_t(frame.fired.size()));
    for (const uint32_t t : frame.fired)
        out.U32(t);
    out.U32(uint32_t(frame.inputs.size()));
    for (const InputEvent &e : frame.inputs)
        EncodeInput(out, e);
    out.U32(uint32_t(frame.hostCalls.size()));
    for (const HostCall &c : frame.hostCalls)
        EncodeHostCall(out, c);
    out.U32(frame.carried);
    if (frame.keyframe) {
        out.U32(uint32_t(frame.snapshot.size()));
        out.Bytes(frame.snapshot.data(), frame.snapshot.size());
    }
}

namespace {

/// Reads a count of records of at least \p minBytes each, refusing one the
/// bytes left cannot hold.
bool
ReadCount(ByteReader &in, size_t minBytes, uint32_t *count, const char *what,
          std::string *error)
{
    *count = in.U32();
    if (in.Failed())
        return Fail(error, std::string("a frame is cut short before its ") + what);
    if (*count > in.Remaining() / minBytes)
        return Fail(error, std::string("a frame's ") + what +
                               " count exceeds the bytes left");
    return true;
}

} // namespace

bool
DecodeFrame(ByteReader &in, const TraceHeader &header, TraceFrame *frame,
            std::string *error)
{
    const uint8_t flags = in.U8();
    frame->tick = in.U64();
    if (in.Failed())
        return Fail(error, "a frame is cut short");
    if (flags & ~uint8_t(kFrameKeyframe | kFrameSeam))
        return Fail(error, "a frame has unknown flags");
    frame->keyframe = (flags & kFrameKeyframe) != 0;
    frame->seam = (flags & kFrameSeam) != 0;
    if (frame->seam && !frame->keyframe)
        return Fail(error, "a seam frame is not a keyframe");
    const std::string at = " (frame of tick " + std::to_string(frame->tick) + ")";

    uint32_t count = 0;
    if (!ReadCount(in, 4 + 5 + 16, &count, "slot", error))
        return false;
    if (frame->keyframe && count != header.slotCount)
        return Fail(error, "a keyframe lists " + std::to_string(count) +
                               " slots, not " + std::to_string(header.slotCount) + at);
    frame->slots.resize(count);
    for (uint32_t k = 0; k < count; ++k) {
        TraceSlotChange &c = frame->slots[k];
        c.slot = in.U32();
        if (!DecodeValue(in, &c.value))
            return Fail(error, "a slot value is cut short or has a bad type" + at);
        c.meta.tick = in.U64();
        c.meta.confidence = in.F32();
        c.meta.source = in.U32();
        if (in.Failed())
            return Fail(error, "a slot change is cut short" + at);
        if (c.slot >= header.slotCount || (k > 0 && c.slot <= frame->slots[k - 1].slot) ||
            (frame->keyframe && c.slot != k))
            return Fail(error, "slot index " + std::to_string(c.slot) +
                                   " is out of range or out of order" + at);
    }

    if (!ReadCount(in, 9, &count, "machine", error))
        return false;
    if (frame->keyframe && count != header.machineCount)
        return Fail(error, "a keyframe lists " + std::to_string(count) +
                               " machines, not " +
                               std::to_string(header.machineCount) + at);
    frame->machines.resize(count);
    for (uint32_t k = 0; k < count; ++k) {
        TraceMachineChange &c = frame->machines[k];
        c.machine = in.U32();
        c.activeState = in.U32();
        const uint8_t blending = in.U8();
        if (in.Failed())
            return Fail(error, "a machine change is cut short" + at);
        if (c.machine >= header.machineCount ||
            (k > 0 && c.machine <= frame->machines[k - 1].machine) ||
            (frame->keyframe && c.machine != k))
            return Fail(error, "machine index " + std::to_string(c.machine) +
                                   " is out of range or out of order" + at);
        if (c.activeState != kNone && c.activeState >= header.stateCount)
            return Fail(error, "machine " + std::to_string(c.machine) +
                                   " names state " + std::to_string(c.activeState) +
                                   ", outside the state table" + at);
        if (blending > 1)
            return Fail(error, "a blend flag is not 0 or 1" + at);
        c.blending = blending != 0;
    }

    if (!ReadCount(in, 4 + 5, &count, "out channel", error))
        return false;
    frame->outs.resize(count);
    for (uint32_t k = 0; k < count; ++k) {
        TraceOutChange &c = frame->outs[k];
        c.channel = in.U32();
        if (!DecodeValue(in, &c.value))
            return Fail(error, "an out channel value is cut short or has a bad "
                               "type" + at);
        if (c.channel >= header.channelCount ||
            (k > 0 && c.channel <= frame->outs[k - 1].channel))
            return Fail(error, "channel index " + std::to_string(c.channel) +
                                   " is out of range or out of order" + at);
    }

    if (!ReadCount(in, 4, &count, "fired transition", error))
        return false;
    frame->fired.resize(count);
    for (uint32_t k = 0; k < count; ++k) {
        frame->fired[k] = in.U32();
        if (frame->fired[k] >= header.transitionCount)
            return Fail(error, "fired transition " + std::to_string(frame->fired[k]) +
                                   " is outside the transition table" + at);
    }

    if (!ReadCount(in, 1 + 12 + 5, &count, "input", error))
        return false;
    frame->inputs.resize(count);
    for (InputEvent &e : frame->inputs) {
        if (!DecodeInput(in, frame->tick, &e, error)) {
            *error += at;
            return false;
        }
        uint32_t bound = kNone;
        switch (e.kind) {
        case InputEvent::Kind::Input:
            bound = header.channelCount;
            if (e.source >= header.sourceCount)
                return Fail(error, "a push names source " + std::to_string(e.source) +
                                       ", outside the source table" + at);
            break;
        case InputEvent::Kind::Drag:
            if (e.source > 1)
                return Fail(error, "a drag's held flag is not 0 or 1" + at);
            break;
        case InputEvent::Kind::Tap:
            bound = header.tapCount;
            break;
        case InputEvent::Kind::SensorAnswer:
            bound = header.sensorCount;
            break;
        case InputEvent::Kind::SourceEnabled:
            bound = header.sourceCount;
            if (e.source > 1)
                return Fail(error, "a source enable is not 0 or 1" + at);
            break;
        case InputEvent::Kind::Held:
            if (e.source > 1)
                return Fail(error, "a hold's flag is not 0 or 1" + at);
            break;
        }
        if (bound != kNone && e.index >= bound)
            return Fail(error, std::string("a ") + InputEventKindName(e.kind) +
                                   " input names index " + std::to_string(e.index) +
                                   ", outside its table" + at);
    }

    if (!ReadCount(in, 1, &count, "host call", error))
        return false;
    frame->hostCalls.resize(count);
    for (HostCall &c : frame->hostCalls) {
        if (!DecodeHostCall(in, &c, error)) {
            *error += at;
            return false;
        }
        if (c.kind == HostCallKind::QuerySensor && c.index >= header.sensorCount)
            return Fail(error, "a sensor query names sensor " + std::to_string(c.index) +
                                   ", outside the sensor table" + at);
        if (c.kind == HostCallKind::EmitEvent && c.index >= header.outputCount)
            return Fail(error, "an event names output " + std::to_string(c.index) +
                                   ", outside the output table" + at);
    }

    frame->carried = in.U32();
    frame->snapshot.clear();
    if (frame->keyframe) {
        const uint32_t size = in.U32();
        if (in.Failed())
            return Fail(error, "a frame is cut short before its snapshot" + at);
        if (size > kMaxSnapshotBytes || size > in.Remaining())
            return Fail(error, "a keyframe's snapshot size exceeds the bytes left" + at);
        frame->snapshot.resize(size);
        in.Bytes(frame->snapshot.data(), size);
    }
    if (in.Failed())
        return Fail(error, "a frame is cut short" + at);
    return true;
}

// --- header, chunks, index ----------------------------------------------------

void
EncodeHeader(ByteBuffer &out, const TraceHeader &header)
{
    const size_t start = out.Size();
    out.Bytes(kMagic, sizeof(kMagic));
    out.U32(kTraceFormatVersion);
    out.U32(uint32_t(kHeaderFixedSize + header.embeddedProgram.size() + kChecksumSize));
    out.U32(header.embeddedProgram.empty() ? 0 : kHeaderEmbedsProgram);
    out.U32(header.keyframeInterval);
    out.U64(header.programHash);
    out.F64(header.tickRate);
    out.U64(header.seed);
    out.U32(header.slotCount);
    out.U32(header.machineCount);
    out.U32(header.stateCount);
    out.U32(header.transitionCount);
    out.U32(header.channelCount);
    out.U32(header.sourceCount);
    out.U32(header.tapCount);
    out.U32(header.sensorCount);
    out.U32(header.outputCount);
    out.U32(uint32_t(header.embeddedProgram.size()));
    out.Bytes(header.embeddedProgram.data(), header.embeddedProgram.size());
    out.U64(TraceFnv1a64(out.Data() + start, out.Size() - start));
}

bool
DecodeHeader(const uint8_t *bytes, size_t size, TraceHeader *header,
             size_t *headerSize, std::string *error)
{
    if (size < kHeaderFixedSize + kChecksumSize)
        return Fail(error, "the file is too short for a .braintrace header (" +
                               std::to_string(size) + " bytes)");
    if (std::memcmp(bytes, kMagic, sizeof(kMagic)) != 0)
        return Fail(error, "not a .braintrace file (bad magic)");
    ByteReader in(bytes, size);
    in.Take(sizeof(kMagic));
    TraceHeader h;
    h.formatVersion = in.U32();
    const uint32_t declared = in.U32();
    const uint32_t flags = in.U32();
    h.keyframeInterval = in.U32();
    h.programHash = in.U64();
    h.tickRate = in.F64();
    h.seed = in.U64();
    h.slotCount = in.U32();
    h.machineCount = in.U32();
    h.stateCount = in.U32();
    h.transitionCount = in.U32();
    h.channelCount = in.U32();
    h.sourceCount = in.U32();
    h.tapCount = in.U32();
    h.sensorCount = in.U32();
    h.outputCount = in.U32();
    const uint32_t embedded = in.U32();
    if (h.formatVersion != kTraceFormatVersion)
        return Fail(error, "format version " + std::to_string(h.formatVersion) +
                               " where " + std::to_string(kTraceFormatVersion) +
                               " was expected");
    if (embedded > kMaxEmbeddedProgram ||
        declared != kHeaderFixedSize + uint64_t(embedded) + kChecksumSize)
        return Fail(error, "the header size does not match its embedded program size");
    if (declared > size)
        return Fail(error, "the header is cut short (" + std::to_string(declared) +
                               " bytes declared, " + std::to_string(size) + " present)");
    if (TraceFnv1a64(bytes, declared - kChecksumSize) !=
        ByteReader(bytes + declared - kChecksumSize, kChecksumSize).U64())
        return Fail(error, "the header checksum does not match");
    if (flags & ~kHeaderEmbedsProgram)
        return Fail(error, "the header has unknown flags");
    if (((flags & kHeaderEmbedsProgram) != 0) != (embedded != 0))
        return Fail(error, "the embedded-program flag disagrees with its size");
    if (h.keyframeInterval == 0)
        return Fail(error, "the keyframe interval is 0");
    if (!(h.tickRate > 0 && h.tickRate <= 1000))
        return Fail(error, "the tick rate is outside (0, 1000]");
    if (h.slotCount > kMaxSlots || h.machineCount > kMaxMachines ||
        h.stateCount > kMaxStates || h.transitionCount > kMaxTransitions ||
        h.channelCount > kMaxChannels || h.sourceCount > kMaxSources ||
        h.tapCount > kMaxTaps || h.sensorCount > kMaxSensors ||
        h.outputCount > kMaxOutputs)
        return Fail(error, "a table size in the header exceeds the program limits");
    h.embeddedProgram.assign(bytes + kHeaderFixedSize,
                             bytes + kHeaderFixedSize + embedded);
    *header = std::move(h);
    *headerSize = declared;
    return true;
}

void
EncodeChunk(ByteBuffer &out, uint64_t firstTick, uint32_t frameCount,
            const uint8_t *frames, size_t frameBytes)
{
    const size_t start = out.Size();
    out.Bytes(kChunkTag, sizeof(kChunkTag));
    out.U32(uint32_t(frameBytes));
    out.U64(firstTick);
    out.U32(frameCount);
    out.U32(kChunkStartsWithKeyframe);
    out.Bytes(frames, frameBytes);
    out.U64(TraceFnv1a64(out.Data() + start, out.Size() - start));
}

void
EncodeIndexAndTrailer(ByteBuffer &out, const std::vector<IndexEntry> &entries,
                      uint64_t indexOffset)
{
    const size_t start = out.Size();
    out.Bytes(kIndexTag, sizeof(kIndexTag));
    out.U32(uint32_t(entries.size()));
    for (const IndexEntry &e : entries) {
        out.U64(e.firstTick);
        out.U64(e.offset);
        out.U32(e.frameCount);
        out.U32(0);
    }
    out.U64(TraceFnv1a64(out.Data() + start, out.Size() - start));
    const size_t trailer = out.Size();
    out.Bytes(kTrailerTag, sizeof(kTrailerTag));
    out.U32(uint32_t(entries.size()));
    out.U64(indexOffset);
    out.U64(TraceFnv1a64(out.Data() + trailer, out.Size() - trailer));
}

bool
EncodeTrace(const TraceHeader &header, const std::vector<TraceFrame> &frames,
            std::vector<uint8_t> *bytes, std::string *error)
{
    ByteBuffer out;
    EncodeHeader(out, header);
    std::vector<IndexEntry> entries;
    ByteBuffer group;
    size_t first = 0;
    for (size_t k = 0; k <= frames.size(); ++k) {
        if (k < frames.size() && !frames[k].keyframe) {
            if (k == 0)
                return Fail(error, "the first frame is not a keyframe");
            continue;
        }
        if (k > first || (k == frames.size() && k > first)) {
            group.Clear();
            for (size_t f = first; f < k; ++f)
                EncodeFrame(group, frames[f]);
            entries.push_back({frames[first].tick, out.Size(), uint32_t(k - first)});
            EncodeChunk(out, frames[first].tick, uint32_t(k - first), group.Data(),
                        group.Size());
        }
        first = k;
    }
    EncodeIndexAndTrailer(out, entries, out.Size());
    bytes->assign(out.Data(), out.Data() + out.Size());
    return true;
}

// --- upgrader -----------------------------------------------------------------

const UpgradeStep *
BuiltinUpgradeSteps(size_t *count)
{
    *count = 0;
    return nullptr;
}

bool
UpgradeImage(std::vector<uint8_t> *image, uint32_t toVersion,
             const UpgradeStep *steps, size_t stepCount, std::string *error)
{
    if (image->size() < sizeof(kMagic) + 4)
        return Fail(error, "the file is too short for a .braintrace header (" +
                               std::to_string(image->size()) + " bytes)");
    if (std::memcmp(image->data(), kMagic, sizeof(kMagic)) != 0)
        return Fail(error, "not a .braintrace file (bad magic)");
    // Each step must raise the stamped version by one; the loop ends after
    // at most toVersion steps.
    for (uint32_t guard = 0; guard <= toVersion; ++guard) {
        const uint32_t version = ByteReader(image->data() + 8, 4).U32();
        if (version == toVersion)
            return true;
        if (version > toVersion)
            return Fail(error, "format version " + std::to_string(version) +
                                   " is newer than this reader (" +
                                   std::to_string(toVersion) + "); update usdBrain");
        const UpgradeStep *step = nullptr;
        for (size_t k = 0; k < stepCount && !step; ++k)
            if (steps[k].fromVersion == version)
                step = &steps[k];
        if (!step)
            return Fail(error, "format version " + std::to_string(version) +
                                   " has no upgrade step");
        std::vector<uint8_t> upgraded;
        if (!step->upgrade(*image, &upgraded, error))
            return false;
        if (upgraded.size() < 12 ||
            ByteReader(upgraded.data() + 8, 4).U32() != version + 1)
            return Fail(error, "the upgrade step from version " +
                                   std::to_string(version) +
                                   " did not stamp version " +
                                   std::to_string(version + 1));
        image->swap(upgraded);
    }
    return Fail(error, "the upgrade did not reach version " + std::to_string(toVersion));
}

} // namespace traceCodec

} // namespace brain
