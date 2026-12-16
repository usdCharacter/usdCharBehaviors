#include "brain_trace_c.h"
#include "brain_c_internal.h"

#include "brainTrace/reader.h"
#include "brainTrace/recorder.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <string>
#include <vector>

/// brain_trace_c: the C API over brainTrace. Compiled into every library
/// that holds brain_c.cpp; it reaches an instance's Core through
/// brain_c_internal.h. No C++ exception leaves it.

namespace {

void
SetError(char **error, const std::string &text) noexcept
{
    if (!error)
        return;
    *error = nullptr;
    char *copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (copy)
        std::memcpy(copy, text.c_str(), text.size() + 1);
    *error = copy;
}

void
SetCaught(char **error) noexcept
{
    try {
        throw;
    } catch (const std::bad_alloc &) {
        SetError(error, "out of memory");
    } catch (const std::exception &e) {
        SetError(error, e.what());
    } catch (...) {
        SetError(error, "an internal error was thrown");
    }
}

void
ClearError(char **error) noexcept
{
    if (error)
        *error = nullptr;
}

std::unique_ptr<brain::Host>
WrapInTraceHost(brain::Host *inner)
{
    return std::make_unique<brain::TraceHost>(inner);
}

/// The TraceHost of an instance made by brain_create_traced, or null.
brain::TraceHost *
TraceHostOf(const brain_instance *brain)
{
    return brain ? dynamic_cast<brain::TraceHost *>(brain->core->wrapper.get())
                 : nullptr;
}

} // namespace

struct brain_trace {
    std::shared_ptr<brain_c_internal::Core> core;
    brain::TraceRecorder recorder;
    brain::TraceFileOutput stream;
    bool streaming = false;
};

struct brain_trace_reader {
    brain::TraceReader reader;
};

extern "C" {

brain_instance *BRAIN_C_CALL
brain_create_traced(const brain_program *program, const brain_host *host,
                    uint64_t seed, char **error)
{
    return brain_c_internal::CreateInstance(program, host, seed, &WrapInTraceHost,
                                            error);
}

brain_trace *BRAIN_C_CALL
brain_trace_attach(brain_instance *brain, const brain_trace_options *options,
                   char **error)
{
    ClearError(error);
    try {
        brain::TraceHost *host = TraceHostOf(brain);
        if (!host) {
            SetError(error, brain ? "the instance was not made with brain_create_traced"
                                  : "no brain");
            return nullptr;
        }
        brain_c_internal::Core &core = *brain->core;
        if (core.traced) {
            SetError(error, "the instance already has a trace attached");
            return nullptr;
        }
        if (core.failed) {
            SetError(error, "the instance is failed: restore it first");
            return nullptr;
        }
        brain::TraceOptions o;
        if (options) {
            const size_t given = options->struct_size;
            const auto has = [given](size_t offset, size_t size) {
                return offset + size <= given;
            };
            if (has(offsetof(brain_trace_options, keyframe_interval), 4) &&
                options->keyframe_interval)
                o.keyframeInterval = options->keyframe_interval;
            if (has(offsetof(brain_trace_options, ring_bytes), 8) && options->ring_bytes) {
                if (options->ring_bytes > uint64_t(~size_t(0))) {
                    SetError(error, "ring_bytes does not fit this platform's size_t");
                    return nullptr;
                }
                o.ringBytes = size_t(options->ring_bytes);
            }
            if (has(offsetof(brain_trace_options, ring_seconds), 8))
                o.ringSeconds = options->ring_seconds;
            if (has(offsetof(brain_trace_options, embed_program), 4))
                o.embedProgram = options->embed_program != 0;
        }
        o.useSeed = true;
        o.seed = core.brain->GetSeed();
        auto trace = std::make_unique<brain_trace>();
        trace->core = brain->core;
        std::string why;
        // The brain's own recording is the recorder's from here on.
        core.brain->SetRecording(false);
        core.recording = false;
        if (!trace->recorder.Attach(core.brain.get(), host, o, &why)) {
            SetError(error, why);
            return nullptr;
        }
        core.traced = true;
        return trace.release();
    } catch (...) {
        SetCaught(error);
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_trace_detach(brain_trace *trace)
{
    try {
        if (!trace)
            return;
        if (trace->streaming) {
            std::string ignored;
            trace->recorder.FinishStream(&ignored);
            trace->stream.Close(&ignored);
        }
        trace->recorder.Detach();
        trace->core->traced = false;
        delete trace;
    } catch (...) {
    }
}

void BRAIN_C_CALL
brain_trace_capture(brain_trace *trace)
{
    try {
        if (trace && !trace->core->failed)
            trace->recorder.CaptureFrame();
    } catch (...) {
    }
}

void BRAIN_C_CALL
brain_trace_note_restore(brain_trace *trace)
{
    try {
        if (trace)
            trace->recorder.NoteRestore();
    } catch (...) {
    }
}

void BRAIN_C_CALL
brain_trace_request_keyframe(brain_trace *trace)
{
    if (trace)
        trace->recorder.RequestKeyframe();
}

uint64_t BRAIN_C_CALL
brain_trace_ring_frame_count(const brain_trace *trace)
{
    return trace ? uint64_t(trace->recorder.GetRingFrameCount()) : 0;
}

uint64_t BRAIN_C_CALL
brain_trace_ring_first_tick(const brain_trace *trace)
{
    return trace ? trace->recorder.GetRingFirstTick() : 0;
}

uint64_t BRAIN_C_CALL
brain_trace_ring_last_tick(const brain_trace *trace)
{
    return trace ? trace->recorder.GetRingLastTick() : 0;
}

int BRAIN_C_CALL
brain_trace_save_ring(const brain_trace *trace, const char *path, char **error)
{
    ClearError(error);
    if (!trace || !path) {
        SetError(error, trace ? "no path" : "no trace");
        return 0;
    }
    try {
        brain::TraceFileOutput out;
        std::string why;
        if (out.Open(path, &why) && trace->recorder.SaveRing(&out, &why) &&
            out.Close(&why))
            return 1;
        SetError(error, why);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

size_t BRAIN_C_CALL
brain_trace_save_ring_bytes(const brain_trace *trace, uint8_t *out, size_t cap)
{
    if (!trace)
        return 0;
    try {
        brain::TraceMemoryOutput memory;
        std::string why;
        if (!trace->recorder.SaveRing(&memory, &why))
            return 0;
        if (out && cap >= memory.bytes.size())
            std::memcpy(out, memory.bytes.data(), memory.bytes.size());
        return memory.bytes.size();
    } catch (...) {
        return 0;
    }
}

int BRAIN_C_CALL
brain_trace_stream_start(brain_trace *trace, const char *path, char **error)
{
    ClearError(error);
    if (!trace || !path) {
        SetError(error, trace ? "no path" : "no trace");
        return 0;
    }
    if (trace->streaming) {
        SetError(error, "a stream is already open: finish it first");
        return 0;
    }
    try {
        std::string why;
        if (!trace->stream.Open(path, &why) ||
            !trace->recorder.StartStream(&trace->stream, &why)) {
            std::string ignored;
            trace->stream.Close(&ignored);
            SetError(error, why);
            return 0;
        }
        trace->streaming = true;
        return 1;
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

int BRAIN_C_CALL
brain_trace_stream_drain(brain_trace *trace, char **error)
{
    ClearError(error);
    if (!trace || !trace->streaming) {
        SetError(error, trace ? "no stream is open" : "no trace");
        return 0;
    }
    try {
        std::string why;
        if (trace->recorder.Drain(&why))
            return 1;
        SetError(error, why);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

int BRAIN_C_CALL
brain_trace_stream_finish(brain_trace *trace, char **error)
{
    ClearError(error);
    if (!trace || !trace->streaming) {
        SetError(error, trace ? "no stream is open" : "no trace");
        return 0;
    }
    try {
        std::string why;
        const bool finished = trace->recorder.FinishStream(&why);
        std::string closeError;
        const bool closed = trace->stream.Close(&closeError);
        if (finished && !closed)
            why = closeError;
        trace->streaming = false;
        if (finished && closed)
            return 1;
        SetError(error, why.empty() ? std::string("the stream could not be closed") : why);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

brain_trace_reader *BRAIN_C_CALL
brain_trace_open(const uint8_t *bytes, size_t size, const brain_program *program,
                 char **error)
{
    ClearError(error);
    if (!bytes || size == 0) {
        SetError(error, "no .braintrace bytes were given");
        return nullptr;
    }
    try {
        auto reader = std::make_unique<brain_trace_reader>();
        std::string why;
        if (!reader->reader.Open(std::vector<uint8_t>(bytes, bytes + size),
                                 program ? program->program : nullptr, &why)) {
            SetError(error, why);
            return nullptr;
        }
        return reader.release();
    } catch (...) {
        SetCaught(error);
    }
    return nullptr;
}

void BRAIN_C_CALL
brain_trace_close(brain_trace_reader *reader)
{
    try {
        delete reader;
    } catch (...) {
    }
}

uint64_t BRAIN_C_CALL
brain_trace_first_tick(const brain_trace_reader *reader)
{
    return reader ? reader->reader.GetFirstTick() : 0;
}

uint64_t BRAIN_C_CALL
brain_trace_last_tick(const brain_trace_reader *reader)
{
    return reader ? reader->reader.GetLastTick() : 0;
}

uint64_t BRAIN_C_CALL
brain_trace_frame_count(const brain_trace_reader *reader)
{
    return reader ? uint64_t(reader->reader.GetFrameCount()) : 0;
}

int BRAIN_C_CALL
brain_trace_resume(const brain_trace_reader *reader, uint64_t tick,
                   brain_instance *brain, char **error)
{
    ClearError(error);
    if (!reader || !brain) {
        SetError(error, reader ? "no brain" : "no reader");
        return 0;
    }
    try {
        std::string why;
        if (reader->reader.Resume(tick, brain->core->brain.get(), TraceHostOf(brain),
                                  &why)) {
            brain->core->failed = false;
            return 1;
        }
        SetError(error, why);
    } catch (...) {
        SetCaught(error);
    }
    return 0;
}

int BRAIN_C_CALL
brain_trace_verify(const brain_trace_reader *reader, const brain_program *program,
                   uint64_t *tick, char **message)
{
    ClearError(message);
    if (!reader) {
        SetError(message, "no reader");
        return 0;
    }
    try {
        const brain::VerifyReport report = brain::VerifyTrace(
            reader->reader, program ? program->program : reader->reader.GetProgram());
        if (report.ok)
            return 1;
        if (tick)
            *tick = report.first.tick;
        SetError(message, report.first.message);
    } catch (...) {
        SetCaught(message);
    }
    return 0;
}

int BRAIN_C_CALL
brain_trace_diff(const brain_trace_reader *a, const brain_trace_reader *b,
                 uint64_t *tick, char **message)
{
    ClearError(message);
    if (!a || !b) {
        SetError(message, "no reader");
        return 0;
    }
    try {
        const brain::DiffReport report = brain::DiffTraces(a->reader, b->reader);
        if (report.identical)
            return 1;
        if (tick)
            *tick = report.first.tick;
        SetError(message, report.headersDiffer && report.first.message.empty()
                              ? report.headerNote
                              : report.first.message);
    } catch (...) {
        SetCaught(message);
    }
    return 0;
}

} // extern "C"
