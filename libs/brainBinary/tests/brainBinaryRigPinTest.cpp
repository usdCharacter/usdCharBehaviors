/// HashRigTable and CheckRigPin.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;

static RigTable
SampleTable()
{
    RigTable t;
    t.inputs = {{"hips.translate", 2}, {"hand_L.ik", 4}, {"blink", 1}};
    t.opOutputs = {"foot_L.grounded", "reach.error"};
    return t;
}

static void
TestHash()
{
    const RigTable empty;
    const RigTable sample = SampleTable();
    const uint64_t h = HashRigTable(sample);
    CHECK(h != 0);
    CHECK(HashRigTable(empty) != 0);
    CHECK(HashRigTable(empty) != h);
    CHECK(HashRigTable(SampleTable()) == h);
    // A fixed value: the hash is stored in files, so it may never change.
    CHECK(HashRigTable(empty) == 0x88201fb960ff6465ull);

    // Order of inputs and of op outputs.
    RigTable t = sample;
    std::swap(t.inputs[0], t.inputs[1]);
    CHECK(HashRigTable(t) != h);
    t = sample;
    std::swap(t.opOutputs[0], t.opOutputs[1]);
    CHECK(HashRigTable(t) != h);

    // A name, a kind, an added or removed entry.
    t = sample;
    t.inputs[2].name = "Blink";
    CHECK(HashRigTable(t) != h);
    t = sample;
    t.inputs[2].hostKind = 2;
    CHECK(HashRigTable(t) != h);
    t = sample;
    t.inputs.push_back({"", 0});
    CHECK(HashRigTable(t) != h);
    t = sample;
    t.opOutputs.pop_back();
    CHECK(HashRigTable(t) != h);
    t = sample;
    t.opOutputs.push_back("");
    CHECK(HashRigTable(t) != h);

    // Separators: the same characters split differently.
    RigTable a, b;
    a.opOutputs = {"ab", "c"};
    b.opOutputs = {"a", "bc"};
    CHECK(HashRigTable(a) != HashRigTable(b));
    a = RigTable();
    b = RigTable();
    a.inputs = {{"ab", 0}, {"c", 0}};
    b.inputs = {{"a", 0}, {"bc", 0}};
    CHECK(HashRigTable(a) != HashRigTable(b));
    a = RigTable();
    b = RigTable();
    a.opOutputs = {"abc"};
    b.opOutputs = {"ab", "c"};
    CHECK(HashRigTable(a) != HashRigTable(b));

    // An input is not an op output of the same name.
    a = RigTable();
    b = RigTable();
    a.inputs = {{"x", 0}};
    b.opOutputs = {"x"};
    CHECK(HashRigTable(a) != HashRigTable(b));
}

static void
TestPin()
{
    const RigTable table = SampleTable();
    Program program;
    program.rig.rigexecFormatVersion = 7;
    program.rig.registryAbiVersion = 12;
    program.rig.tableHash = HashRigTable(table);
    std::string error = "untouched";

    CHECK(CheckRigPin(program, &table, 7, 12, &error));
    CHECK(error == "untouched");
    CHECK(CheckRigPin(program, &table, 7, 12, nullptr));

    error.clear();
    CHECK(!CheckRigPin(program, &table, 8, 12, &error));
    CHECK_CONTAINS(error, ".rigexec format 7, this rig is 8");
    CHECK_CONTAINS(error, "recompile the brain against this rig");

    error.clear();
    CHECK(!CheckRigPin(program, &table, 7, 13, &error));
    CHECK_CONTAINS(error, "op registry ABI 12, this host has 13");
    CHECK_CONTAINS(error, "recompile the brain against this rig");

    RigTable other = table;
    other.inputs[0].hostKind = 3;
    error.clear();
    CHECK(!CheckRigPin(program, &other, 7, 12, &error));
    CHECK_CONTAINS(error, "tables differ");
    CHECK_CONTAINS(error, "recompile the brain against this rig");
    CHECK(!CheckRigPin(program, &other, 7, 12, nullptr));

    // The format mismatch is reported before the table mismatch.
    error.clear();
    CHECK(!CheckRigPin(program, &other, 9, 13, &error));
    CHECK_CONTAINS(error, ".rigexec format");

    // No table: only a brain compiled against no rig passes, whatever
    // the versions say.
    error.clear();
    CHECK(!CheckRigPin(program, nullptr, 7, 12, &error));
    CHECK_CONTAINS(error, "compiled against a rig but none is bound");
    Program unbound;
    CHECK(unbound.rig.tableHash == 0);
    CHECK(CheckRigPin(unbound, nullptr, 0, 0, &error));
    CHECK(CheckRigPin(unbound, nullptr, 7, 12, nullptr));
    unbound.rig.rigexecFormatVersion = 3;
    CHECK(CheckRigPin(unbound, nullptr, 7, 12, nullptr));

    // A brain compiled against no rig does not bind to a rig: no table
    // hashes to 0.
    error.clear();
    CHECK(!CheckRigPin(Program(), &table, 0, 0, &error));
    CHECK_CONTAINS(error, "tables differ");
    const RigTable empty;
    CHECK(!CheckRigPin(Program(), &empty, 0, 0, nullptr));

    // The pin survives a write and a read.
    Program rich = BuildRichProgram();
    rich.rig.tableHash = HashRigTable(table);
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(rich, &bytes, nullptr));
    Program back;
    CHECK(ReadProgram(bytes.data(), bytes.size(), &back, nullptr));
    CHECK(CheckRigPin(back, &table, 7, 12, nullptr));
    CHECK(!CheckRigPin(back, &other, 7, 12, nullptr));
}

int
main()
{
    TestHash();
    TestPin();
    return Finish("brainBinaryRigPinTest");
}
