// Installed-package check, C++ side: every public header of the USD-free
// band is reachable by its <library>/<header> spelling, and a program
// compiled, written, read back and ticked through the installed static
// libraries behaves.

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainBinary/program.h"
#include "brainBinary/value.h"
#include "brainCompile/compile.h"
#include "brainCompile/desc.h"
#include "brainCompile/hostKinds.h"
#include "brainOps/ops.h"
#include "brainRobot/jointLoop.h"
#include "brainRuntime/runtime.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

// With a path argument, also writes the compiled program there as a
// .brainexec, for the engine loop example to load.
int
main(int argc, char **argv)
{
    int failures = 0;
    auto check = [&failures](bool ok, const char *what) {
        if (!ok) {
            std::printf("FAIL %s\n", what);
            ++failures;
        }
    };

    check(brain::kBrainFormatVersion == EXPECT_FORMAT_VERSION,
          "kBrainFormatVersion matches the package's usdBrain_FORMAT_VERSION");
    check(brain::FindOp("math.add") != nullptr, "the op registry holds math.add");
    check(brain::CanWriteHostKind(brain::ValueType::Float, brain::kHostKindDouble),
          "hostKinds.h is usable");

    // out = in + 1, through one channel, one node and one slot write.
    // brainRobot comes with the static C API's libraries: a program with
    // no bridge has no joint loop.
    {
        brain::Program empty;
        std::string why;
        check(brain::JointLoop::Create(empty, 0, &why) == nullptr && !why.empty(),
              "JointLoop::Create refuses a bridge the program lacks");
    }

    brain::BrainDesc desc;
    desc.label = "consumer";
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
    const bool compiled = brain::Compile(desc, program.get(), &diagnostics);
    for (const brain::Diagnostic &d : diagnostics)
        std::printf("  %s: %s\n", d.code.c_str(), d.message.c_str());
    check(compiled, "the description compiles");
    if (!compiled)
        return 1;

    std::vector<uint8_t> bytes;
    std::string error;
    check(brain::WriteProgram(*program, &bytes, &error), "the program writes");
    auto loaded = std::make_shared<brain::Program>();
    check(brain::ReadProgram(bytes.data(), bytes.size(), loaded.get(), &error),
          "the program reads back");
    uint32_t version = 0;
    check(brain::PeekFormatVersion(bytes.data(), bytes.size(), &version) &&
              version == brain::kBrainFormatVersion,
          "the file is stamped with the format version");

    if (argc > 1) {
        std::FILE *file = std::fopen(argv[1], "wb");
        const bool wrote = file &&
            std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
        check((!file || std::fclose(file) == 0) && wrote,
              "the .brainexec is written to the path given");
    }

    std::unique_ptr<brain::Brain> instance =
        brain::Brain::Create(loaded, nullptr, &error);
    check(instance != nullptr, "an instance is created");
    if (!instance) {
        std::printf("  %s\n", error.c_str());
        return 1;
    }
    check(instance->PushInput(0, 0, brain::Value::Float(41)), "the input is taken");
    instance->Tick();
    check(instance->GetSlot(1) == brain::Value::Float(42), "out is in + 1");

    std::printf("usdBrain static libraries: .brainexec format %u, %zu ops\n",
                unsigned(brain::kBrainFormatVersion), brain::GetOpCount());
    return failures ? 1 : 0;
}
