// Installed-package check, brainTrace: a recorder attached to a brain made
// with a TraceHost, a few hundred ticks, the ring saved to memory, opened
// with TraceReader and re-simulated bit for bit by VerifyTrace.

#include "brainCompile/compile.h"
#include "brainCompile/desc.h"
#include "brainRuntime/runtime.h"
#include "brainTrace/reader.h"
#include "brainTrace/recorder.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

int
main()
{
    // out = in + 1: one channel, one node, one slot write.
    brain::BrainDesc desc;
    desc.label = "consumerTrace";
    desc.slots.resize(2);
    desc.slots[0].label = "in";
    desc.slots[1].label = "out";
    brain::SourceDesc source;
    source.label = "player";
    desc.sources.push_back(source);
    brain::ChannelDesc channel;
    channel.label = "in";
    channel.slot = 0;
    desc.channels.push_back(channel);
    brain::NodeDesc node;
    node.label = "addOne";
    node.op = "math.add";
    node.inputs = {brain::DescRef::Slot(0),
                   brain::DescRef::Const(brain::Value::Float(1))};
    desc.nodes.push_back(node);
    brain::SlotWriteDesc write;
    write.source = brain::DescRef::Node(0);
    write.slot = 1;
    desc.slotWrites.push_back(write);

    auto program = std::make_shared<brain::Program>();
    std::vector<brain::Diagnostic> diagnostics;
    if (!brain::Compile(desc, program.get(), &diagnostics)) {
        std::printf("FAIL the description does not compile\n");
        return 1;
    }

    brain::TraceHost host;
    std::string error;
    std::unique_ptr<brain::Brain> instance = brain::Brain::Create(program, &host, &error);
    brain::TraceRecorder recorder;
    brain::TraceOptions options;
    options.keyframeInterval = 16;
    if (!instance || !recorder.Attach(instance.get(), &host, options, &error)) {
        std::printf("FAIL attach: %s\n", error.c_str());
        return 1;
    }
    for (int tick = 1; tick <= 200; ++tick) {
        instance->PushInput(0, 0, brain::Value::Float(float(tick % 13)));
        recorder.Tick();
    }
    brain::TraceMemoryOutput out;
    if (!recorder.SaveRing(&out, &error)) {
        std::printf("FAIL save: %s\n", error.c_str());
        return 1;
    }
    brain::TraceReader reader;
    if (!reader.Open(out.bytes, program, &error)) {
        std::printf("FAIL open: %s\n", error.c_str());
        return 1;
    }
    const brain::VerifyReport report = brain::VerifyTrace(reader, program);
    if (!report.ok || reader.GetLastTick() != 200) {
        std::printf("FAIL verify: %s\n", report.first.message.c_str());
        return 1;
    }
    std::printf("brainTrace: %zu frames, %llu ticks verified\n", reader.GetFrameCount(),
                (unsigned long long)report.ticksChecked);
    return 0;
}
