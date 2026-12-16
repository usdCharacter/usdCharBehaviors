#include "brainTrace/codec.h"
#include "brainTrace/reader.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace brain {

namespace {

uint32_t
Bits(float f)
{
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

std::string
FloatText(float f)
{
    char text[48];
    std::snprintf(text, sizeof(text), "%.9g", double(f));
    return text;
}

std::string
MetaText(const SlotMeta &m)
{
    return "tick " + std::to_string(m.tick) + " confidence " + FloatText(m.confidence) +
           " source " + (m.source == kNone ? std::string("none")
                                           : std::to_string(m.source));
}

std::string
StateText(uint32_t state, const Program *program)
{
    if (state == kNone)
        return "none";
    std::string text = std::to_string(state);
    if (program && state < program->states.size() && !program->states[state].label.empty())
        text += " \"" + program->states[state].label + "\"";
    return text;
}

std::string
Named(const char *what, uint32_t index, const std::string *label)
{
    std::string text = std::string(what) + " " + std::to_string(index);
    if (label && !label->empty())
        text += " \"" + *label + "\"";
    return text;
}

std::string
SlotName(uint32_t slot, const Program *program)
{
    return Named("slot", slot,
                 program && slot < program->slots.size() ? &program->slots[slot].label
                                                         : nullptr);
}

std::string
MachineName(uint32_t machine, const Program *program)
{
    return Named("machine", machine,
                 program && machine < program->machines.size()
                     ? &program->machines[machine].label
                     : nullptr);
}

std::string
ChannelName(uint32_t channel, const Program *program)
{
    return Named("out channel", channel,
                 program && channel < program->channels.size()
                     ? &program->channels[channel].label
                     : nullptr);
}

std::string
FiredText(const std::vector<uint32_t> &fired, const Program *program)
{
    std::string text = "[";
    for (size_t k = 0; k < fired.size(); ++k) {
        text += (k ? ", " : "") + std::to_string(fired[k]);
        if (program && fired[k] < program->transitions.size() &&
            !program->transitions[fired[k]].label.empty())
            text += " \"" + program->transitions[fired[k]].label + "\"";
    }
    return text + "]";
}

bool
SameInput(const InputEvent &a, const InputEvent &b)
{
    return a.kind == b.kind && a.tick == b.tick && a.index == b.index &&
           a.source == b.source && Bits(a.confidence) == Bits(b.confidence) &&
           a.value == b.value;
}

/// Fills \p d and returns true at the first difference.
struct Comparer {
    const Program *program = nullptr;
    const char *expectedWho = "in the trace";
    const char *actualWho = "when re-simulated";
    Divergence *d = nullptr;

    bool
    Set(DivergenceKind kind, uint64_t tick, uint32_t index, std::string expected,
        std::string actual, const std::string &what)
    {
        d->kind = kind;
        d->tick = tick;
        d->index = index;
        d->expected = std::move(expected);
        d->actual = std::move(actual);
        d->message = "tick " + std::to_string(tick) + ": " + what + " is " +
                     d->expected + " " + expectedWho + ", " + d->actual + " " +
                     actualWho;
        return true;
    }

    bool
    Inputs(uint64_t tick, const std::vector<InputEvent> &expected,
           const std::vector<InputEvent> &actual)
    {
        const size_t n = std::max(expected.size(), actual.size());
        for (size_t k = 0; k < n; ++k) {
            const bool have = k < expected.size(), got = k < actual.size();
            if (have && got && SameInput(expected[k], actual[k]))
                continue;
            return Set(DivergenceKind::Input, tick, uint32_t(k),
                       have ? FormatInputEvent(expected[k]) : std::string("absent"),
                       got ? FormatInputEvent(actual[k]) : std::string("absent"),
                       "input " + std::to_string(k));
        }
        return false;
    }

    /// Slots, meta, machines, fired transitions and out channels.
    bool
    State(const TraceState &e, const TraceState &a)
    {
        const uint64_t tick = e.tick;
        if (e.slots.size() != a.slots.size() ||
            e.activeStates.size() != a.activeStates.size() ||
            e.hasOut.size() != a.hasOut.size())
            return Set(DivergenceKind::Frame, tick, kNone,
                       std::to_string(e.slots.size()) + " slots",
                       std::to_string(a.slots.size()) + " slots", "the table size");
        for (uint32_t s = 0; s < e.slots.size(); ++s)
            if (e.slots[s] != a.slots[s])
                return Set(DivergenceKind::Slot, tick, s, FormatTraceValue(e.slots[s]),
                           FormatTraceValue(a.slots[s]), SlotName(s, program));
        for (uint32_t s = 0; s < e.slotMeta.size(); ++s) {
            const SlotMeta &x = e.slotMeta[s], &y = a.slotMeta[s];
            if (x.tick != y.tick || Bits(x.confidence) != Bits(y.confidence) ||
                x.source != y.source)
                return Set(DivergenceKind::SlotMeta, tick, s, MetaText(x), MetaText(y),
                           "the meta of " + SlotName(s, program));
        }
        for (uint32_t m = 0; m < e.activeStates.size(); ++m)
            if (e.activeStates[m] != a.activeStates[m])
                return Set(DivergenceKind::ActiveState, tick, m,
                           StateText(e.activeStates[m], program),
                           StateText(a.activeStates[m], program),
                           "the active state of " + MachineName(m, program));
        for (uint32_t m = 0; m < e.blending.size(); ++m)
            if (e.blending[m] != a.blending[m])
                return Set(DivergenceKind::Blending, tick, m,
                           e.blending[m] ? "blending" : "not blending",
                           a.blending[m] ? "blending" : "not blending",
                           "the blend flag of " + MachineName(m, program));
        if (e.frame.fired != a.frame.fired)
            return Set(DivergenceKind::FiredTransitions, tick, kNone,
                       FiredText(e.frame.fired, program),
                       FiredText(a.frame.fired, program), "the fired transitions");
        for (uint32_t c = 0; c < e.hasOut.size(); ++c)
            if (e.hasOut[c] != a.hasOut[c] || (e.hasOut[c] && e.outs[c] != a.outs[c]))
                return Set(DivergenceKind::OutChannel, tick, c,
                           e.hasOut[c] ? FormatTraceValue(e.outs[c]) : "absent",
                           a.hasOut[c] ? FormatTraceValue(a.outs[c]) : "absent",
                           ChannelName(c, program));
        return false;
    }

    /// \p queriesByIndex: compare QuerySensor calls by sensor only.
    bool
    Calls(uint64_t tick, const std::vector<HostCall> &expected,
          const std::vector<HostCall> &actual, bool queriesByIndex)
    {
        const size_t n = std::max(expected.size(), actual.size());
        for (size_t k = 0; k < n; ++k) {
            const bool have = k < expected.size(), got = k < actual.size();
            if (have && got) {
                const HostCall &x = expected[k], &y = actual[k];
                if (queriesByIndex && x.kind == HostCallKind::QuerySensor &&
                    y.kind == HostCallKind::QuerySensor && x.index == y.index)
                    continue;
                if (x == y)
                    continue;
            }
            return Set(DivergenceKind::HostCall, tick, uint32_t(k),
                       have ? FormatHostCall(expected[k]) : std::string("absent"),
                       got ? FormatHostCall(actual[k]) : std::string("absent"),
                       "host call " + std::to_string(k));
        }
        return false;
    }
};

/// The brain's observable state, in a trace's terms.
void
CaptureState(const Brain &brain, const TraceHeader &header, TraceState *state)
{
    state->tick = brain.GetTick();
    state->slots.resize(header.slotCount);
    state->slotMeta.resize(header.slotCount);
    for (uint32_t s = 0; s < header.slotCount; ++s) {
        state->slots[s] = brain.GetSlot(s);
        state->slotMeta[s] = brain.GetSlotMeta(s);
    }
    state->activeStates.resize(header.machineCount);
    state->blending.resize(header.machineCount);
    for (uint32_t m = 0; m < header.machineCount; ++m) {
        state->activeStates[m] = brain.GetActiveState(m);
        state->blending[m] = brain.IsBlending(m) ? 1 : 0;
    }
    state->hasOut.assign(header.channelCount, 0);
    state->outs.assign(header.channelCount, Value());
    const Program &p = brain.GetProgram();
    for (uint32_t c = 0; c < header.channelCount; ++c) {
        if (p.channels[c].direction != ChannelDirection::Out)
            continue;
        Value v;
        if (brain.GetOutChannel(c, &v)) {
            state->hasOut[c] = 1;
            state->outs[c] = v;
        }
    }
    state->frame.fired = brain.GetFiredTransitions();
}

bool
DecodeCalls(const traceCodec::ByteBuffer &log, uint32_t count,
            std::vector<HostCall> *calls)
{
    calls->assign(count, HostCall());
    traceCodec::ByteReader in(log.Data(), log.Size());
    for (HostCall &c : *calls)
        if (!traceCodec::DecodeHostCall(in, &c, nullptr))
            return false;
    return in.Remaining() == 0;
}

std::string
SizesNote(const TraceHeader &h, const Program &p)
{
    std::string note;
    const auto check = [&](const char *what, uint32_t a, size_t b) {
        if (a != b)
            note += std::string(note.empty() ? "" : ", ") + what + " " +
                    std::to_string(a) + " in the trace, " + std::to_string(b) +
                    " in the program";
    };
    check("slots", h.slotCount, p.slots.size());
    check("machines", h.machineCount, p.machines.size());
    check("states", h.stateCount, p.states.size());
    check("transitions", h.transitionCount, p.transitions.size());
    check("channels", h.channelCount, p.channels.size());
    check("sources", h.sourceCount, p.sources.size());
    check("taps", h.tapCount, p.taps.size());
    check("sensors", h.sensorCount, p.sensors.size());
    check("outputs", h.outputCount, p.outputs.size());
    return note;
}

} // namespace

const char *
DivergenceKindName(DivergenceKind kind)
{
    switch (kind) {
    case DivergenceKind::None: return "none";
    case DivergenceKind::Program: return "program";
    case DivergenceKind::Restore: return "restore";
    case DivergenceKind::Frame: return "frame";
    case DivergenceKind::Input: return "input";
    case DivergenceKind::Slot: return "slot";
    case DivergenceKind::SlotMeta: return "slot-meta";
    case DivergenceKind::ActiveState: return "active-state";
    case DivergenceKind::Blending: return "blending";
    case DivergenceKind::FiredTransitions: return "fired";
    case DivergenceKind::OutChannel: return "out-channel";
    case DivergenceKind::HostCall: return "host-call";
    case DivergenceKind::Snapshot: return "snapshot";
    }
    return "unknown";
}

VerifyReport
VerifyTrace(const TraceReader &reader, std::shared_ptr<const Program> program,
            const VerifyOptions &options)
{
    VerifyReport report;
    Divergence &d = report.first;
    const TraceHeader &header = reader.GetHeader();
    const auto fail = [&](DivergenceKind kind, uint64_t tick, const std::string &why) {
        d.kind = kind;
        d.tick = tick;
        d.message = "tick " + std::to_string(tick) + ": " + why;
        return report;
    };
    if (!program)
        return fail(DivergenceKind::Program, reader.GetFirstTick(), "no program to verify with");
    uint64_t hash = 0;
    std::string why;
    if (!TraceProgramHash(*program, &hash, &why))
        return fail(DivergenceKind::Program, reader.GetFirstTick(),
                    "the program cannot be written: " + why);
    report.programMatches = hash == header.programHash;
    const Program *labels = program.get();
    if (!report.programMatches) {
        const std::string sizes = SizesNote(header, *program);
        char text[96];
        std::snprintf(text, sizeof(text), "content hash %016" PRIx64 " in the trace, %016" PRIx64,
                      header.programHash, hash);
        if (!sizes.empty())
            return fail(DivergenceKind::Program, reader.GetFirstTick(),
                        std::string("the program differs (") + text + "): " + sizes);
        if (reader.GetFrameCount() > 0 && reader.GetFirstTick() != 0)
            return fail(DivergenceKind::Program, reader.GetFirstTick(),
                        std::string("the program differs (") + text +
                            ") and the trace does not start at tick 0, so no "
                            "keyframe can be restored");
    }

    TraceHost host(nullptr);
    host.SetReplaying(true);
    traceCodec::ByteBuffer log;
    uint32_t logCount = 0;
    host.SetLog(&log, &logCount);
    std::unique_ptr<Brain> brain = Brain::Create(program, &host, header.seed, &why);
    if (!brain)
        return fail(DivergenceKind::Program, reader.GetFirstTick(),
                    "cannot create a brain of the program: " + why);
    brain->SetRecording(true);

    Comparer compare;
    compare.program = labels;
    compare.d = &d;
    TraceState expected, actual;
    TraceFrame next;
    std::vector<HostCall> calls, expectedCalls;
    std::vector<InputEvent> replay, recorded;
    std::vector<uint8_t> snapshot;
    // The first `skip` inputs of the next frame are already in the brain:
    // restored with a keyframe (and so not in its recording) or fed right
    // after the previous tick, as they arrived in the recorded run.
    size_t skip = 0;
    bool skippedByRestore = false;
    const size_t frameCount = reader.GetFrameCount();
    for (size_t k = 0; k < frameCount; ++k) {
        const bool ok = k == 0 ? reader.Seek(reader.GetFrameTick(0), &expected)
                               : reader.Step(&expected);
        if (!ok)
            return fail(DivergenceKind::Frame, reader.GetFrameTick(k),
                        "the frame cannot be decoded");
        const TraceFrame &frame = expected.frame;
        const bool nextContinues = k + 1 < frameCount &&
                                   reader.GetFrameTick(k + 1) == frame.tick + 1;
        if (k == 0 || frame.seam) {
            // A fresh brain each time: restoring over the replay's own
            // state would queue resets of the rig inputs it had set, which
            // the recorded run issued on the seam tick itself.
            if (k != 0) {
                brain = Brain::Create(program, &host, header.seed, &why);
                if (!brain)
                    return fail(DivergenceKind::Program, frame.tick,
                                "cannot create a brain of the program: " + why);
                brain->SetRecording(true);
            }
            if (report.programMatches) {
                if (!brain->Restore(frame.snapshot.data(), frame.snapshot.size()))
                    return fail(DivergenceKind::Restore, frame.tick,
                                "the brain refuses the keyframe's snapshot");
                skip = frame.carried;
                skippedByRestore = true;
            } else if (k != 0) {
                return fail(DivergenceKind::Program, frame.tick,
                            "the program differs and the trace has a seam here, so "
                            "the keyframe cannot be restored");
            } else {
                // A fresh brain holds none of the inputs that arrived
                // before the first capture: feed them.
                skip = 0;
                if (frame.carried > 0 && nextContinues && reader.GetFrame(k + 1, &next)) {
                    replay.assign(next.inputs.begin(),
                                  next.inputs.begin() +
                                      long(std::min<size_t>(frame.carried, next.inputs.size())));
                    brain->ReplayNextTick(replay);
                    skip = replay.size();
                    skippedByRestore = false;
                }
            }
            ++report.restores;
            host.ClearLog();
            CaptureState(*brain, header, &actual);
            if (compare.State(expected, actual))
                return report;
            continue;
        }

        const size_t from = std::min(skip, frame.inputs.size());
        replay.assign(frame.inputs.begin() + long(from), frame.inputs.end());
        if (skippedByRestore)
            recorded = replay;
        else
            recorded = frame.inputs;
        skip = 0;
        brain->ReplayNextTick(replay);
        host.ClearLog();
        brain->Tick();
        ++report.ticksChecked;
        if (brain->GetTick() != frame.tick)
            return fail(DivergenceKind::Frame, frame.tick, "the replay is at tick " +
                                                               std::to_string(brain->GetTick()));
        if (compare.Inputs(frame.tick, recorded, brain->GetRecording()))
            return report;
        brain->ClearRecording();
        CaptureState(*brain, header, &actual);
        if (compare.State(expected, actual))
            return report;
        // A query the recording answered is replayed without asking.
        expectedCalls.clear();
        for (const HostCall &c : frame.hostCalls) {
            bool absorbed = false;
            if (c.kind == HostCallKind::QuerySensor)
                for (const InputEvent &e : frame.inputs)
                    absorbed = absorbed || (e.kind == InputEvent::Kind::SensorAnswer &&
                                            e.index == c.index);
            if (!absorbed)
                expectedCalls.push_back(c);
        }
        if (!DecodeCalls(log, logCount, &calls))
            return fail(DivergenceKind::HostCall, frame.tick,
                        "the replay's host calls cannot be decoded");
        if (compare.Calls(frame.tick, expectedCalls, calls, true))
            return report;

        // Inputs that arrived between the tick and its capture.
        bool carriedFed = frame.carried == 0;
        if (frame.carried > 0 && nextContinues && !reader.GetFrame(k + 1, &next))
            return fail(DivergenceKind::Frame, reader.GetFrameTick(k + 1),
                        "the frame cannot be decoded");
        if (frame.carried > 0 && nextContinues && !next.seam) {
            replay.assign(next.inputs.begin(),
                          next.inputs.begin() +
                              long(std::min<size_t>(frame.carried, next.inputs.size())));
            brain->ReplayNextTick(replay);
            skip = replay.size();
            skippedByRestore = false;
            carriedFed = true;
        }
        // A keyframe whose carried inputs the trace does not hold (the
        // last frame) has a snapshot the replay cannot match.
        if (frame.keyframe && carriedFed && report.programMatches &&
            options.compareSnapshots) {
            snapshot.resize(brain->Snapshot(nullptr, 0));
            brain->Snapshot(snapshot.data(), snapshot.size());
            if (snapshot != frame.snapshot) {
                size_t at = 0;
                while (at < snapshot.size() && at < frame.snapshot.size() &&
                       snapshot[at] == frame.snapshot[at])
                    ++at;
                d.kind = DivergenceKind::Snapshot;
                d.tick = frame.tick;
                d.index = uint32_t(at);
                d.expected = std::to_string(frame.snapshot.size()) + " bytes";
                d.actual = std::to_string(snapshot.size()) + " bytes";
                d.message = "tick " + std::to_string(frame.tick) +
                            ": the snapshot differs from byte " + std::to_string(at) +
                            " (" + d.expected + " in the trace, " + d.actual +
                            " when re-simulated): state the trace does not show "
                            "separately (op state, smoothing, fades, clips) diverged";
                return report;
            }
        }
    }
    report.ok = true;
    return report;
}

DiffReport
DiffTraces(const TraceReader &a, const TraceReader &b)
{
    DiffReport report;
    Divergence &d = report.first;
    const TraceHeader &x = a.GetHeader(), &y = b.GetHeader();
    std::string note;
    const auto differ = [&](const std::string &what, const std::string &left,
                            const std::string &right) {
        note += (note.empty() ? "" : "; ") + what + " " + left + " in a, " + right + " in b";
    };
    if (x.programHash != y.programHash) {
        char l[24], r[24];
        std::snprintf(l, sizeof(l), "%016" PRIx64, x.programHash);
        std::snprintf(r, sizeof(r), "%016" PRIx64, y.programHash);
        differ("program", l, r);
    }
    if (x.seed != y.seed)
        differ("seed", std::to_string(x.seed), std::to_string(y.seed));
    if (std::memcmp(&x.tickRate, &y.tickRate, sizeof(double)) != 0)
        differ("tick rate", std::to_string(x.tickRate), std::to_string(y.tickRate));
    const bool sizes = x.slotCount != y.slotCount || x.machineCount != y.machineCount ||
                       x.stateCount != y.stateCount ||
                       x.transitionCount != y.transitionCount ||
                       x.channelCount != y.channelCount || x.sourceCount != y.sourceCount ||
                       x.tapCount != y.tapCount || x.sensorCount != y.sensorCount ||
                       x.outputCount != y.outputCount;
    if (sizes)
        note += std::string(note.empty() ? "" : "; ") + "the table sizes differ";
    report.headersDiffer = !note.empty();
    report.headerNote = note;
    if (sizes) {
        d.kind = DivergenceKind::Program;
        d.message = "the traces are of programs with different table sizes";
        return report;
    }
    if (a.GetFrameCount() == 0 || b.GetFrameCount() == 0) {
        d.kind = DivergenceKind::Frame;
        d.message = "a trace has no frames";
        return report;
    }
    const uint64_t from = std::max(a.GetFirstTick(), b.GetFirstTick());
    const uint64_t to = std::min(a.GetLastTick(), b.GetLastTick());
    report.firstTick = from;
    report.lastTick = to;
    if (from > to) {
        d.kind = DivergenceKind::Frame;
        d.message = "the traces share no tick";
        return report;
    }

    Comparer compare;
    compare.program = a.ProgramMatches() ? a.GetProgram().get() : nullptr;
    compare.expectedWho = "in a";
    compare.actualWho = "in b";
    compare.d = &d;
    TraceState sa, sb;
    bool haveA = false, haveB = false;
    // Walk both frame lists in tick order over [from, to].
    size_t ia = 0, ib = 0;
    while (ia < a.GetFrameCount() && a.GetFrameTick(ia) < from)
        ++ia;
    while (ib < b.GetFrameCount() && b.GetFrameTick(ib) < from)
        ++ib;
    for (;;) {
        const bool moreA = ia < a.GetFrameCount() && a.GetFrameTick(ia) <= to;
        const bool moreB = ib < b.GetFrameCount() && b.GetFrameTick(ib) <= to;
        if (!moreA && !moreB)
            break;
        const uint64_t ta = moreA ? a.GetFrameTick(ia) : ~uint64_t(0);
        const uint64_t tb = moreB ? b.GetFrameTick(ib) : ~uint64_t(0);
        if (ta != tb) {
            const uint64_t tick = std::min(ta, tb);
            compare.Set(DivergenceKind::Frame, tick, kNone,
                        ta == tick ? "present" : "absent",
                        tb == tick ? "present" : "absent", "the frame");
            return report;
        }
        const bool okA = haveA && sa.frameIndex + 1 == ia ? a.Step(&sa) : a.Seek(ta, &sa);
        const bool okB = haveB && sb.frameIndex + 1 == ib ? b.Step(&sb) : b.Seek(tb, &sb);
        haveA = haveB = true;
        if (!okA || !okB) {
            compare.Set(DivergenceKind::Frame, ta, kNone, okA ? "readable" : "unreadable",
                        okB ? "readable" : "unreadable", "the frame");
            return report;
        }
        ++report.ticksCompared;
        if (compare.Inputs(ta, sa.frame.inputs, sb.frame.inputs) ||
            compare.State(sa, sb) ||
            compare.Calls(ta, sa.frame.hostCalls, sb.frame.hostCalls, false))
            return report;
        ++ia;
        ++ib;
    }
    report.identical = !report.headersDiffer;
    return report;
}

} // namespace brain
