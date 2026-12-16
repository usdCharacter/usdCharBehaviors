// brainRig over the smallest real .rigexec (empty tables, no op nodes),
// opened by rigExec::RigExecRuntimeReader without an op registry: the rig
// table is empty, a pin made from it passes and any other pin is refused
// with a message to recompile, a RigHost write is refused by index, and a
// TapReader of a program without taps feeds nothing.
#include "brainRig/rigBinding.h"

#include "brainBinary/binary.h"
#include "rigExec/api/registry.h"
#include "rigExecRuntime/runtime.h"

#include "rigTestSupport.h"

#include <memory>
#include <string>
#include <vector>

using namespace brain;
using brainRigTest::AddTap;
using brainRigTest::Contains;

namespace {

void
CountFeed(void *context, uint32_t, const Value &)
{
    ++*static_cast<int *>(context);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("expected the minimal.rigexec fixture\n");
        return 2;
    }
    std::vector<uint8_t> bytes;
    if (!brainRigTest::LoadFile(argv[1], &bytes))
        return 1;
    std::string error;
    const auto reader =
        rigExec::RigExecRuntimeReader::Open(bytes.data(), bytes.size(), &error);
    if (!reader) {
        std::printf("open %s: %s\n", argv[1], error.c_str());
        return 1;
    }

    const RigTable table = MakeRigTable(*reader);
    CHECK(table.inputs.empty() && table.opOutputs.empty());
    CHECK(table.inputs.size() == reader->GetHostInputCount());

    // The pin of the reader's own table passes.
    Program program;
    program.rig = MakeRigPin(table);
    CHECK(program.rig.tableHash != 0);
    CHECK(CheckRigPin(program, *reader, &error));

    // Any other pin is refused, and the reason says to recompile.
    Program changed = program;
    changed.rig.tableHash ^= 1;
    error.clear();
    CHECK(!CheckRigPin(changed, *reader, &error));
    CHECK(Contains(error, "recompile"));
    changed = program;
    changed.rig.rigexecFormatVersion += 1;
    error.clear();
    CHECK(!CheckRigPin(changed, *reader, &error));
    CHECK(Contains(error, "recompile") && Contains(error, ".rigexec format"));
    changed = program;
    changed.rig.registryAbiVersion += 1;
    error.clear();
    CHECK(!CheckRigPin(changed, *reader, &error));
    CHECK(Contains(error, "recompile") && Contains(error, "registry ABI"));
    // A brain compiled against no rig does not fit a rig either.
    error.clear();
    CHECK(!CheckRigPin(Program(), *reader, &error));
    CHECK(Contains(error, "recompile"));

    // A write past the rig's inputs fails in the host, not in the rig.
    RigHost host(reader.get());
    const double value = 1;
    CHECK(!host.SetRigInput(0, 0, &value));
    CHECK(Contains(host.GetLastError(), "the rig has 0 host inputs"));
    CHECK(!host.ResetRigInput(0));
    CHECK(host.GetFailureCount() == 2);
    host.CommitRigInputs();
    CHECK(reader->Execute(&error));

    // No taps: nothing is fed, before or after an Execute.
    auto taps = TapReader::Create(program, *reader, &error);
    CHECK(taps);
    if (taps) {
        int fed = 0;
        CHECK(taps->GetTapCount() == 0);
        CHECK(taps->ForEach(CountFeed, &fed) == 0 && fed == 0);
        std::vector<std::pair<uint32_t, Value>> values(3);
        CHECK(taps->Read(&values) == 0 && values.empty());
    }

    // A tap of an op output the rig does not publish names itself.
    Program tapped = program;
    AddTap(&tapped, 0, ValueType::Float, "footContact");
    error.clear();
    CHECK(!TapReader::Create(tapped, *reader, &error));
    CHECK(Contains(error, "footContact") &&
          Contains(error, "the rig publishes 0"));

    // None of this needed an op registry.
    CHECK(!rigExec::RigExecRegistry::IsInitialized());
    return brainRigTest::Finish("testRigMinimal");
}
