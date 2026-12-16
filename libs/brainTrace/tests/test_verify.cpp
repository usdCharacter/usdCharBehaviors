/// The determinism checker and the trace diff: a good trace verifies; an
/// input altered in the file, another program, and a kernel that
/// misbehaves on one tick are each pinned to the tick they first change;
/// two runs that differ are told apart at the first differing tick.

#include "traceTestUtil.h"

#include "brainOps/ops.h"
#include "brainTrace/codec.h"

using namespace traceTest;

namespace {

std::vector<TraceFrame>
Frames(const TraceReader &reader)
{
    std::vector<TraceFrame> frames(reader.GetFrameCount());
    for (size_t k = 0; k < frames.size(); ++k)
        CHECK(reader.GetFrame(k, &frames[k]));
    return frames;
}

/// The frames, changed by \p edit, written again with fresh checksums.
template <class Edit>
std::vector<uint8_t>
Reseal(const TraceReader &reader, Edit edit)
{
    std::vector<TraceFrame> frames = Frames(reader);
    edit(frames);
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK(traceCodec::EncodeTrace(reader.GetHeader(), frames, &bytes, &error));
    return bytes;
}

/// Sets the first input of \p kind and \p index at or after \p tick to a
/// value of its type no run feeds (0.123 in every float component);
/// returns its tick.
uint64_t
AlterInput(std::vector<TraceFrame> &frames, uint64_t tick, InputEvent::Kind kind,
           uint32_t index)
{
    for (TraceFrame &f : frames) {
        if (f.tick < tick)
            continue;
        for (InputEvent &e : f.inputs) {
            if (e.kind != kind || e.index != index)
                continue;
            for (int k = 0; k < ValueTypeFloatCount(e.value.type); ++k)
                e.value.f[k] = 0.123f;
            return f.tick;
        }
    }
    return 0;
}

void
TestAlteredInputs()
{
    RunOptions o;
    o.ticks = 600;
    o.trace.keyframeInterval = 60;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader = OpenOrDie(run.stream.bytes, run.program);
    VerifyReport report = VerifyTrace(reader, run.program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());

    struct Case {
        InputEvent::Kind kind;
        uint32_t index;
        uint64_t from;
        uint32_t slot;   // the slot it lands in
        uint64_t lands;  // ticks after the input's tick
    };
    // Sink: move is slot 0, vspeed slot 5, the sensor's result slot 7.
    const Case cases[] = {
        {InputEvent::Kind::Input, Sink::kMove, 200, 0, 0},
        {InputEvent::Kind::Tap, Sink::kVspeed, 333, 5, 0},
        {InputEvent::Kind::SensorAnswer, 0, 401, 7, 1},
    };
    for (const Case &c : cases) {
        // An altered input that changes nothing (a push that loses the
        // arbitration, a value the channel range clamps away) verifies:
        // try inputs from `from` on until one shows.
        bool found = false;
        for (uint64_t from = c.from; from < c.from + 60 && !found; ++from) {
            uint64_t altered = 0;
            const std::vector<uint8_t> bytes =
                Reseal(reader, [&](std::vector<TraceFrame> &f) {
                    altered = AlterInput(f, from, c.kind, c.index);
                });
            CHECK(altered >= from);
            TraceReader tampered = OpenOrDie(bytes, run.program);
            CHECK(tampered.GetWarning().empty());
            report = VerifyTrace(tampered, run.program);
            if (report.ok)
                continue;
            found = true;
            CHECK_MSG(report.first.tick == altered + c.lands &&
                          report.first.kind == DivergenceKind::Slot &&
                          report.first.index == c.slot,
                      "altered %s at %llu: %s", InputEventKindName(c.kind),
                      (unsigned long long)altered, report.first.message.c_str());
            from = altered;
        }
        CHECK_MSG(found, "no altered %s input showed", InputEventKindName(c.kind));
    }

    // A recorded slot value changed (the trace no longer tells the truth).
    const std::vector<uint8_t> lying = Reseal(reader, [](std::vector<TraceFrame> &f) {
        for (TraceSlotChange &c : f[250].slots)
            if (c.slot == 8)
                c.value.f[0] += 1;
    });
    TraceReader liar = OpenOrDie(lying, run.program);
    report = VerifyTrace(liar, run.program);
    CHECK_MSG(!report.ok && report.first.tick == 250, "%s", report.first.message.c_str());

    // A recorded host call dropped.
    const std::vector<uint8_t> quiet = Reseal(reader, [](std::vector<TraceFrame> &f) {
        f[300].hostCalls.erase(f[300].hostCalls.begin());
    });
    TraceReader dropped = OpenOrDie(quiet, run.program);
    report = VerifyTrace(dropped, run.program);
    CHECK_MSG(!report.ok && report.first.tick == 300 &&
                  report.first.kind == DivergenceKind::HostCall,
              "%s", report.first.message.c_str());

    // A keyframe snapshot damaged where no slot shows it: the snapshot
    // check catches it (and its own trailing hash makes Restore refuse it
    // at the first keyframe).
    const std::vector<uint8_t> damaged = Reseal(reader, [](std::vector<TraceFrame> &f) {
        f[120].snapshot[40] ^= 1;
    });
    TraceReader bent = OpenOrDie(damaged, run.program);
    report = VerifyTrace(bent, run.program);
    CHECK_MSG(!report.ok && report.first.tick == 120 &&
                  report.first.kind == DivergenceKind::Snapshot,
              "%s", report.first.message.c_str());
}

void
TestOtherProgram()
{
    RunOptions o;
    o.ticks = 600;
    Run run;
    CHECK(run.Go(o));
    TraceReader reader;
    std::string error;
    CHECK(reader.Open(run.stream.bytes, run.program, &error));

    // Only a label differs: the hash differs, the behaviour does not.
    auto relabelled = std::make_shared<Program>(*run.program);
    relabelled->slots[0].label = "renamed";
    VerifyReport report = VerifyTrace(reader, relabelled);
    CHECK_MSG(report.ok && !report.programMatches, "%s", report.first.message.c_str());

    // A slower blend on Ground -> Jump: the first tick it shows.
    auto slower = std::make_shared<Program>(*run.program);
    slower->transitions[0].blendTicks = 9;
    uint64_t fired = 0;
    for (uint64_t t = 1; t <= 600 && !fired; ++t)
        for (const uint32_t tr : run.observed[t].frame.fired)
            if (tr == 0)
                fired = t;
    CHECK(fired > 0);
    report = VerifyTrace(reader, slower);
    CHECK(!report.ok && !report.programMatches);
    CHECK_MSG(report.first.tick > fired && report.first.tick <= fired + 9 &&
                  report.first.kind != DivergenceKind::Program,
              "fired at %llu: %s", (unsigned long long)fired, report.first.message.c_str());

    // Other table sizes.
    auto bigger = std::make_shared<Program>(*run.program);
    SlotDef extra;
    extra.label = "extra";
    bigger->slots.push_back(extra);
    report = VerifyTrace(reader, bigger);
    CHECK(!report.ok && report.first.kind == DivergenceKind::Program);
    CHECK(report.first.message.find("slots") != std::string::npos);

    // A trace that does not start at tick 0 cannot be replayed with
    // another program.
    RunOptions late = o;
    late.trace.ringSeconds = 1.0;
    Run ringRun;
    CHECK(ringRun.Go(late));
    TraceMemoryOutput saved;
    CHECK(ringRun.recorder.SaveRing(&saved, &error));
    TraceReader windowed = OpenOrDie(saved.bytes, ringRun.program);
    CHECK(windowed.GetFirstTick() > 0);
    CHECK(VerifyTrace(windowed, ringRun.program).ok);
    report = VerifyTrace(windowed, slower);
    CHECK(!report.ok && report.first.kind == DivergenceKind::Program &&
          report.first.tick == windowed.GetFirstTick());
}

uint64_t g_glitchTick = 0;

void
Glitch(const OpContext &ctx, const Value *in, Value *out)
{
    out[0] = Value::Float(in[0].f[0] + (ctx.tick == g_glitchTick ? 1.0f : 0.0f));
}

void
TestPerturbedKernel()
{
    OpInfo info;
    info.name = "brainTraceTest.glitch";
    info.inputCount = 1;
    info.inputTypes[0] = ValueType::Float;
    info.inputNames[0] = "in";
    info.outputCount = 1;
    info.outputTypes[0] = ValueType::Float;
    info.outputNames[0] = "out";
    info.kernel = Glitch;
    CHECK(RegisterOp(info));

    Builder b;
    const uint32_t input = b.Slot(Value::Float(0));
    const uint32_t output = b.Slot(Value::Float(0));
    b.Source(0);
    b.Channel(input, Value::Float(0), "in");
    const uint32_t wire = b.Op("brainTraceTest.glitch", {S(input)});
    b.Write(W(wire), output);
    b.OutChannel(output, "out");
    const std::shared_ptr<const Program> program = b.Done();

    TraceHost host(nullptr);
    std::string error;
    std::unique_ptr<Brain> brain = Brain::Create(program, &host, &error);
    CHECK(brain);
    TraceRecorder recorder;
    TraceMemoryOutput out;
    TraceOptions options;
    options.keyframeInterval = 64;
    CHECK(recorder.Attach(brain.get(), &host, options, &error));
    CHECK(recorder.StartStream(&out, &error));
    for (uint64_t t = 1; t <= 300; ++t) {
        brain->PushInput(0, 0, Value::Float(float(t % 11)));
        recorder.Tick();
    }
    CHECK(recorder.FinishStream(&error));
    TraceReader reader = OpenOrDie(out.bytes, program);
    CHECK(VerifyTrace(reader, program).ok);

    // The same build, a kernel that goes wrong on tick 137.
    g_glitchTick = 137;
    const VerifyReport report = VerifyTrace(reader, program);
    g_glitchTick = 0;
    CHECK(!report.ok);
    CHECK_MSG(report.first.tick == 137 && report.first.kind == DivergenceKind::Slot &&
                  report.first.index == output,
              "%s", report.first.message.c_str());
    CHECK(report.first.expected == "float 5" && report.first.actual == "float 6");
    std::printf("perturbed kernel: %s\n", report.first.message.c_str());
}

void
TestDiff()
{
    RunOptions o;
    o.ticks = 300;
    Run a, b;
    CHECK(a.Go(o));
    CHECK(b.Go(o));
    TraceReader ra = OpenOrDie(a.stream.bytes, a.program);
    TraceReader rb = OpenOrDie(b.stream.bytes, b.program);
    DiffReport report = DiffTraces(ra, rb);
    CHECK(report.identical && report.ticksCompared == 301);

    // Without the source switches, the first difference is the switch on
    // tick 13.
    RunOptions quiet = o;
    quiet.toggleSources = false;
    Run c;
    CHECK(c.Go(quiet));
    TraceReader rc = OpenOrDie(c.stream.bytes, c.program);
    report = DiffTraces(ra, rc);
    CHECK(!report.identical && !report.headersDiffer);
    CHECK_MSG(report.first.tick == 13 && report.first.kind == DivergenceKind::Input,
              "%s", report.first.message.c_str());

    // Another seed: the headers say so.
    Run d;
    CHECK(d.Go(o, 11));
    TraceReader rd = OpenOrDie(d.stream.bytes, d.program);
    report = DiffTraces(ra, rd);
    CHECK(report.headersDiffer && !report.identical);
    CHECK(report.headerNote.find("program") != std::string::npos);

    // Overlap only: a window of the same run.
    RunOptions windowed = o;
    windowed.trace.ringSeconds = 1.0;
    Run e;
    CHECK(e.Go(windowed));
    TraceMemoryOutput saved;
    std::string error;
    CHECK(e.recorder.SaveRing(&saved, &error));
    TraceReader re = OpenOrDie(saved.bytes, e.program);
    report = DiffTraces(ra, re);
    CHECK_MSG(report.identical && report.firstTick == re.GetFirstTick() &&
                  report.lastTick == 300,
              "%s", report.first.message.c_str());
}

} // namespace

int
main()
{
    TestAlteredInputs();
    TestOtherProgram();
    TestPerturbedKernel();
    TestDiff();
    return Finish("brainTraceVerify");
}
