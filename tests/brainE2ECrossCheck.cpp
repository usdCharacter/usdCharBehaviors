// Cross-library checks: what brainCompile emits against what brainBinary
// reads back, what brainRuntime does with it, and what the C API shows of
// it. Every brain here goes BrainDesc -> Compile -> WriteProgram ->
// ReadProgram before it runs, and every scripted run is repeated through
// the C API and compared bit for bit.
#include "cRunner.h"
#include "e2eSupport.h"
#include "exampleBrain.h"
#include "programCompare.h"

#include "brainBinary/binary.h"
#include "brainOps/ops.h"

#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace e2e;

namespace {

struct Built {
    std::shared_ptr<const Program> program; // as read back from `bytes`
    std::vector<uint8_t> bytes;
    std::vector<Diagnostic> diagnostics;
};

/// Compiles \p desc and takes it through the file format: the program a
/// test runs is the one ReadProgram returned. False, with the reason
/// printed, when any step fails.
bool
Build(const BrainDesc &desc, Built *built)
{
    const std::shared_ptr<const Program> compiled =
        CompileDesc(desc, &built->diagnostics);
    CHECK(compiled);
    if (!compiled)
        return false;
    std::string error;
    const bool valid = ValidateProgram(*compiled, &error);
    CHECK_MSG(valid, "'%s': %s", desc.label.c_str(), error.c_str());
    const bool wrote = WriteProgram(*compiled, &built->bytes, &error);
    CHECK_MSG(wrote, "'%s': %s", desc.label.c_str(), error.c_str());
    auto loaded = std::make_shared<Program>();
    const bool read = wrote && ReadProgram(built->bytes.data(),
                                           built->bytes.size(), loaded.get(),
                                           &error);
    CHECK_MSG(read, "'%s': the runtime's reader refuses what the compiler "
                    "wrote: %s", desc.label.c_str(), error.c_str());
    if (!read)
        return false;
    // Nothing the compiler set is lost or changed by the file.
    std::string where;
    CHECK_MSG(SamePrograms(*compiled, *loaded, &where),
              "'%s': the program read back differs from the compiled one in "
              "its %s", desc.label.c_str(), where.c_str());
    std::vector<uint8_t> again;
    CHECK(WriteProgram(*loaded, &again, &error));
    CHECK_MSG(again == built->bytes, "'%s': the file does not round-trip",
              desc.label.c_str());
    built->program = loaded;
    return valid;
}

/// What a script does before each tick.
using FeedFn = std::function<void(Runner *runner, uint64_t tick)>;

/// Runs \p feed for \p ticks through the C++ runtime and through the C
/// API and demands the same host calls and snapshot bytes on every tick;
/// then rolls the C instance back to the middle and demands the same
/// again. \p label names the brain in a failure.
void
CheckCParity(const Built &built, uint64_t ticks, const FeedFn &feed,
             const char *label)
{
    auto cpp = CppRunner::Create(built.program, built.program->seed);
    auto c = CRunner::Create(built.bytes, *built.program, built.program->seed);
    CHECK(cpp && c);
    if (!cpp || !c)
        return;
    CHECK_MSG(cpp->Snapshot() == c->Snapshot(), "%s: tick 0", label);
    const uint64_t middle = ticks / 2;
    std::vector<std::vector<uint8_t>> snapshots(ticks + 1);
    std::vector<uint64_t> queriesAtMiddle;
    size_t linesAtMiddle = 0;
    for (uint64_t tick = 1; tick <= ticks; ++tick) {
        feed(cpp.get(), tick);
        feed(c.get(), tick);
        cpp->Tick();
        c->Tick();
        snapshots[tick] = cpp->Snapshot();
        if (snapshots[tick] != c->Snapshot() ||
            cpp->LastTickLines() != c->LastTickLines()) {
            CHECK_MSG(false, "%s: the C API and the C++ runtime differ on "
                             "tick %llu", label, (unsigned long long)tick);
            return;
        }
        if (tick == middle) {
            queriesAtMiddle = c->log.sensorQueries;
            linesAtMiddle = c->log.lines.size();
        }
    }
    CHECK(cpp->log.lines == c->log.lines);
    if (middle == 0)
        return;
    // Rollback: the host's own state (its query counters) goes back too.
    const std::vector<std::string> tail(c->log.lines.begin() + long(linesAtMiddle),
                                        c->log.lines.end());
    CHECK(c->Restore(snapshots[middle]));
    c->log.sensorQueries = queriesAtMiddle;
    c->log.lines.clear();
    for (uint64_t tick = middle + 1; tick <= ticks; ++tick) {
        feed(c.get(), tick);
        c->Tick();
        if (c->Snapshot() != snapshots[tick]) {
            CHECK_MSG(false, "%s: the rollback diverges on tick %llu", label,
                      (unsigned long long)tick);
            return;
        }
    }
    CHECK_MSG(c->log.lines == tail, "%s: host calls after the rollback", label);
}

/// Contains without the printed complaint, for searching several messages.
bool
Mentions(const std::string &text, const char *part)
{
    return text.find(part) != std::string::npos;
}

size_t
CountPrefix(const std::vector<std::string> &lines, const char *prefix)
{
    size_t count = 0;
    for (const std::string &line : lines)
        count += line.compare(0, std::strlen(prefix), prefix) == 0;
    return count;
}

bool
HasLine(const std::vector<std::string> &lines, const std::string &line)
{
    for (const std::string &l : lines)
        if (l == line)
            return true;
    return false;
}

std::string
SetDouble(uint32_t input, double value)
{
    return "set " + std::to_string(input) + " kind 0 " +
           Hex(&value, sizeof(value));
}

/// A value of \p type drawn from \p rng.
Value
Draw(Xorshift *rng, ValueType type)
{
    const float a = rng->Unit(4);
    const float b = rng->Unit(4);
    const float c = rng->Unit(4);
    const uint64_t bits = rng->Next();
    switch (type) {
    case ValueType::Bool: return Value::Bool(bits & 1);
    case ValueType::Event: return Value::Event(bits & 1);
    case ValueType::Int: return Value::Int(int32_t(bits % 201) - 100);
    case ValueType::Float: return Value::Float(a);
    case ValueType::Float2: return Value::Float2(a, b);
    case ValueType::Float3: return Value::Float3(a, b, c);
    default:
        // A unit quaternion about one axis: exact components.
        switch (bits % 4) {
        case 0: return Value::Quatf(0, 0, 0, 1);
        case 1: return Value::Quatf(1, 0, 0, 0);
        case 2: return Value::Quatf(0, 1, 0, 0);
        default: return Value::Quatf(0, 0, 1, 0);
        }
    }
}

// --- every op the registry has ---------------------------------------------

/// Every registered op twice in one brain: once with each input fed from
/// a channel slot of the input's type, once with every input left at its
/// default; every output written to a slot of its own. The compiler must
/// accept it, the file must round-trip, the runtime must bind it, and on
/// each tick every output slot must hold what the op's kernel gives for
/// that tick's inputs. The brain also binds a slot to a rig input of
/// every host kind a brain value can be written to, so the C API's and
/// the C++ runtime's conversions are compared for each.
void
TestEveryOp()
{
    const size_t opCount = GetOpCount();
    CHECK(opCount >= 40);

    DescBuilder b;
    b.d.label = "EveryOp";
    b.d.seed = 0xfeedULL;
    const uint32_t script = b.Source("Script", SourceKind::Script, 0);

    // Three input slots per type, each filled by a channel.
    const int kPerType = 3;
    uint32_t inSlot[kValueTypeCount][kPerType];
    uint32_t inChannel[kValueTypeCount][kPerType];
    for (uint8_t t = 0; t < kValueTypeCount; ++t)
        for (int k = 0; k < kPerType; ++k) {
            const std::string name = std::string("in:") +
                                     ValueTypeName(ValueType(t)) + ":" +
                                     std::to_string(k);
            inSlot[t][k] = b.Slot(name, ValueType(t));
            inChannel[t][k] = b.Channel(name, ValueType(t), inSlot[t][k]);
        }

    // One always-on binding per pair hostKinds.h allows.
    struct KindUse {
        ValueType type;
        uint8_t hostKind;
    };
    const KindUse kinds[] = {
        {ValueType::Float, kHostKindDouble},  {ValueType::Float, kHostKindFloat},
        {ValueType::Bool, kHostKindBool},     {ValueType::Int, kHostKindInt},
        {ValueType::Float3, kHostKindVec3d},  {ValueType::Float3, kHostKindVec3f},
        {ValueType::Float3, kHostKindMatrix4d},
        {ValueType::Quatf, kHostKindMatrix4d},
    };
    const uint32_t kindCount = uint32_t(sizeof(kinds) / sizeof(kinds[0]));
    b.d.rigInputCount = kindCount;
    for (uint32_t k = 0; k < kindCount; ++k) {
        CHECK(CanWriteHostKind(kinds[k].type, kinds[k].hostKind));
        b.RigBinding(std::string("bind:") + ValueTypeName(kinds[k].type) + ":" +
                         HostKindName(kinds[k].hostKind),
                     DescRef::Slot(inSlot[uint8_t(kinds[k].type)][k % kPerType]),
                     k, kinds[k].hostKind);
    }

    struct NodeUse {
        const OpInfo *op;
        bool defaults;
        uint32_t inputs[kOpMaxInputs];  // slot per input (fed nodes)
        uint32_t outputs[kOpMaxOutputs]; // slot per output
    };
    std::vector<NodeUse> uses;
    for (size_t i = 0; i < opCount; ++i) {
        const OpInfo *op = GetOp(i);
        for (int pass = 0; pass < 2; ++pass) {
            NodeUse use;
            use.op = op;
            use.defaults = pass == 1;
            NodeDesc node;
            node.label = std::string(op->name) + (pass ? ":defaults" : ":fed");
            node.op = op->name;
            node.opVersion = op->version;
            for (uint8_t k = 0; k < op->inputCount && !use.defaults; ++k) {
                const uint8_t t = uint8_t(op->inputTypes[k]);
                use.inputs[k] = inSlot[t][(i + k) % kPerType];
                node.inputs.push_back(DescRef::Slot(use.inputs[k]));
            }
            b.d.nodes.push_back(node);
            const uint32_t index = uint32_t(b.d.nodes.size() - 1);
            for (uint8_t k = 0; k < op->outputCount; ++k) {
                use.outputs[k] = b.Slot(node.label + ":out" + std::to_string(k),
                                        op->outputTypes[k]);
                b.SlotWrite(DescRef::Node(index, k), use.outputs[k]);
            }
            uses.push_back(use);
        }
    }

    Built built;
    if (!Build(b.d, &built))
        return;
    CHECK(!HasDiagnostic(built.diagnostics, Diagnostic::Severity::Error, ""));
    const Program &p = *built.program;
    CHECK(p.ops.size() == uses.size());
    // No node depends on another, so the run order is the authored order.
    for (size_t i = 0; i < p.ops.size() && i < b.d.nodes.size(); ++i)
        CHECK(p.ops[i].label == b.d.nodes[i].label);

    auto runner = CppRunner::Create(built.program, p.seed);
    CHECK(runner);
    if (!runner)
        return;

    const auto feed = [&](Runner *r, uint64_t tick, std::vector<Value> *fed) {
        Xorshift rng(tick * 7919 + 17);
        for (uint8_t t = 0; t < kValueTypeCount; ++t)
            for (int k = 0; k < kPerType; ++k) {
                const Value v = Draw(&rng, ValueType(t));
                // An event channel left unpushed reads 0, as one pushed 0.
                CHECK(r->Push(inChannel[t][k], script, v));
                if (fed)
                    (*fed)[inSlot[t][k]] = v;
            }
    };

    // The reference: each kernel run by hand on the same inputs, with
    // state words of its own.
    std::vector<std::vector<uint32_t>> state(uses.size());
    for (size_t n = 0; n < uses.size(); ++n)
        state[n].assign(uses[n].op->stateWords, 0);
    const uint64_t zeroAge[kOpMaxInputs] = {0, 0, 0, 0};
    const float fullConfidence[kOpMaxInputs] = {1, 1, 1, 1};
    size_t mismatches = 0;
    for (uint64_t tick = 1; tick <= 60; ++tick) {
        std::vector<Value> fed(p.slots.size());
        feed(runner.get(), tick, &fed);
        runner->Tick();
        // Every binding wrote its input, in the input's kind, then one
        // commit. Scalars arrive as the value itself.
        const std::vector<std::string> lines = runner->LastTickLines();
        CHECK(CountPrefix(lines, "set ") == kindCount);
        CHECK(CountPrefix(lines, "commit") == 1);
        for (uint32_t k = 0; k < kindCount; ++k) {
            const Value v = fed[inSlot[uint8_t(kinds[k].type)][k % kPerType]];
            const std::string head = "set " + std::to_string(k) + " kind " +
                                     std::to_string(unsigned(kinds[k].hostKind)) +
                                     " ";
            CHECK(CountPrefix(lines, head.c_str()) == 1);
            const double asDouble = double(v.f[0]);
            const uint8_t asBool = v.i != 0;
            const double asVec3d[3] = {double(v.f[0]), double(v.f[1]),
                                       double(v.f[2])};
            switch (kinds[k].hostKind) {
            case kHostKindDouble:
                CHECK(HasLine(lines, head + Hex(&asDouble, sizeof(asDouble))));
                break;
            case kHostKindFloat:
                CHECK(HasLine(lines, head + Hex(&v.f[0], sizeof(float))));
                break;
            case kHostKindBool:
                CHECK(HasLine(lines, head + Hex(&asBool, 1)));
                break;
            case kHostKindInt:
                CHECK(HasLine(lines, head + Hex(&v.i, sizeof(int32_t))));
                break;
            case kHostKindVec3d:
                CHECK(HasLine(lines, head + Hex(asVec3d, sizeof(asVec3d))));
                break;
            case kHostKindVec3f:
                CHECK(HasLine(lines, head + Hex(v.f, 3 * sizeof(float))));
                break;
            case kHostKindMatrix4d:
                if (kinds[k].type == ValueType::Float3) {
                    // A translation: row-major, in the last row.
                    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 1};
                    m[12] = asVec3d[0];
                    m[13] = asVec3d[1];
                    m[14] = asVec3d[2];
                    CHECK(HasLine(lines, head + Hex(m, sizeof(m))));
                }
                break;
            default:
                break;
            }
        }
        for (size_t n = 0; n < uses.size(); ++n) {
            const NodeUse &use = uses[n];
            const OpInfo &op = *use.op;
            OpContext ctx;
            ctx.dt = float(1.0 / p.tickRate);
            ctx.seed = p.seed;
            ctx.tick = tick;
            ctx.node = uint32_t(n);
            ctx.state = op.stateWords ? state[n].data() : nullptr;
            ctx.inputAge = zeroAge;
            ctx.inputConfidence = fullConfidence;
            Value in[kOpMaxInputs];
            Value out[kOpMaxOutputs];
            for (uint8_t k = 0; k < op.inputCount; ++k)
                in[k] = use.defaults ? op.inputDefaults[k] : fed[use.inputs[k]];
            if (op.breaksCycle) {
                // Publishes last tick's state, then stores this tick's.
                Value unused[kOpMaxOutputs];
                op.emit(ctx, in, out);
                op.kernel(ctx, in, unused);
            } else {
                op.kernel(ctx, in, out);
            }
            for (uint8_t k = 0; k < op.outputCount; ++k) {
                const Value got = runner->GetSlot(use.outputs[k]);
                if (!(got == out[k]) && mismatches++ < 10)
                    std::printf("  op '%s'%s output %u on tick %llu: %s, the "
                                "kernel gives %s\n", op.name,
                                use.defaults ? " (defaults)" : "", unsigned(k),
                                (unsigned long long)tick, ValueText(got).c_str(),
                                ValueText(out[k]).c_str());
            }
        }
    }
    CHECK(mismatches == 0);

    CheckCParity(built, 40,
                 [&](Runner *r, uint64_t tick) { feed(r, tick, nullptr); },
                 "EveryOp");
}

/// The runtime binds an op only at exactly the registered version, and
/// there is no op upgrader, so the compiler refuses every other version:
/// whatever it accepts, Brain::Create binds.
void
TestOpVersion()
{
    OpInfo info;
    info.name = "e2e.passthrough";
    info.version = 2;
    info.inputCount = 1;
    info.inputTypes[0] = ValueType::Float;
    info.inputDefaults[0] = Value::Float(0);
    info.inputNames[0] = "a";
    info.outputCount = 1;
    info.outputTypes[0] = ValueType::Float;
    info.outputNames[0] = "result";
    info.kernel = [](const OpContext &, const Value *in, Value *out) {
        out[0] = in[0];
    };
    CHECK(RegisterOp(info));

    const auto make = [](uint16_t version) {
        DescBuilder b;
        b.d.label = "OpVersion";
        const uint32_t out = b.Slot("out", ValueType::Float);
        const uint32_t node = b.Node("Pass", "e2e.passthrough",
                                     {DescRef::Const(Value::Float(3))});
        b.d.nodes[node].opVersion = version;
        b.SlotWrite(DescRef::Node(node), out);
        return b.d;
    };

    // The registered version compiles and runs.
    {
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(Compile(make(2), &program, &diagnostics));
        std::string error;
        auto brain = Brain::Create(std::make_shared<const Program>(program),
                                   nullptr, &error);
        CHECK(brain);
        if (brain) {
            brain->Tick();
            CHECK(brain->GetSlot(0) == Value::Float(3));
        }
    }
    // A newer version than the registry's is a compile error.
    {
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(make(3), &program, &diagnostics));
        CHECK(HasDiagnostic(diagnostics, Diagnostic::Severity::Error,
                            "unknown-op"));
    }
    // An older version is a compile error too, and says why.
    {
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(make(1), &program, &diagnostics));
        CHECK(HasDiagnostic(diagnostics, Diagnostic::Severity::Error,
                            "unknown-op"));
        bool explained = false;
        for (const Diagnostic &d : diagnostics)
            explained |= Mentions(d.message, "authored for version 1") &&
                         Mentions(d.message, "registry has version 2") &&
                         Mentions(d.message, "upgrades are not supported");
        CHECK(explained);
    }
    // A program stamped with another version (from elsewhere) is refused
    // by Create with both versions named.
    {
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(Compile(make(2), &program, &diagnostics));
        program.ops[0].opVersion = 1;
        std::string error;
        CHECK(!Brain::Create(std::make_shared<const Program>(program), nullptr,
                             &error));
        CHECK(Contains(error, "version 1, the registry has 2"));
    }
}

// --- nested machines ---------------------------------------------------------

/// A machine under a state: it runs only while that state is active,
/// restarts or resumes as resetOnEnter says, and its states' outputs are
/// written only while it runs. Outputs named by a state are otherwise
/// off; an onExit output is on for the exit tick.
void
TestNestedMachines(bool resetOnEnter)
{
    DescBuilder b;
    b.d.label = resetOnEnter ? "NestedReset" : "NestedResume";
    b.d.rigInputCount = 5;
    const uint32_t script = b.Source("Script", SourceKind::Script, 0);
    const uint32_t go = b.Slot("go", ValueType::Bool);
    const uint32_t stop = b.Slot("stop", ValueType::Bool);
    const uint32_t sub = b.Slot("sub", ValueType::Bool);
    const uint32_t chGo = b.Channel("Go", ValueType::Bool, go);
    const uint32_t chStop = b.Channel("Stop", ValueType::Bool, stop);
    const uint32_t chSub = b.Channel("Sub", ValueType::Bool, sub);

    const uint32_t inS1 = b.LayerDrive("InS1", 0, kHostKindDouble, 1, 0);
    const uint32_t inS2 = b.LayerDrive("InS2", 1, kHostKindDouble, 1, 0);
    const uint32_t inActive = b.LayerDrive("InActive", 2, kHostKindDouble, 1, 0);
    const uint32_t onExit = b.LayerDrive("OnExit", 3, kHostKindDouble, 1, 0);
    const uint32_t always = b.LayerDrive("Always", 4, kHostKindDouble, 0.5, 0);

    const uint32_t top = b.Machine("Top");
    const uint32_t idle = b.State("Idle", top);
    const uint32_t active = b.State("Active", top);
    // The child is authored before its states exist: indices only.
    const uint32_t child = b.Machine("Sub", active);
    const uint32_t s1 = b.State("S1", child);
    const uint32_t s2 = b.State("S2", child);
    b.d.states[active].resetOnEnter = resetOnEnter;
    b.d.states[active].onEnter = {inActive};
    b.d.states[active].onExit = {onExit};
    b.d.states[s1].onUpdate = {inS1};
    b.d.states[s2].onUpdate = {inS2};
    b.Transition("Start", idle, active, DescRef::Slot(go));
    b.Transition("Stop", active, idle, DescRef::Slot(stop));
    b.Transition("Next", s1, s2, DescRef::Slot(sub));

    Built built;
    if (!Build(b.d, &built))
        return;
    const Program &p = *built.program;
    CHECK(p.states[active].childMachine == child);
    CHECK(p.machines[child].parentState == active);
    CHECK(p.outputs[always].always && !p.outputs[inS1].always &&
          !p.outputs[onExit].always);

    const FeedFn feed = [&](Runner *r, uint64_t tick) {
        if (tick == 2 || tick == 6)
            CHECK(r->Push(chGo, script, Value::Bool(true)));
        if (tick == 3)
            CHECK(r->Push(chSub, script, Value::Bool(true)));
        if (tick == 4 || tick == 8)
            CHECK(r->Push(chStop, script, Value::Bool(true)));
    };
    auto runner = CppRunner::Create(built.program, p.seed);
    CHECK(runner);
    if (!runner)
        return;
    // The child machine as it should be after each tick; index 0 unused.
    const uint32_t resumed = resetOnEnter ? s1 : s2;
    const uint32_t wantTop[] = {0, idle, active, active, idle, idle,
                                active, active, idle, idle};
    const uint32_t wantChild[] = {0, kNone, s1, s2, kNone, kNone,
                                  resumed, resumed, kNone, kNone};
    for (uint64_t tick = 1; tick <= 9; ++tick) {
        feed(runner.get(), tick);
        runner->Tick();
        const std::vector<std::string> lines = runner->LastTickLines();
        CHECK_MSG(runner->GetActiveState(top) == wantTop[tick],
                  "tick %llu top", (unsigned long long)tick);
        CHECK_MSG(runner->GetActiveState(child) == wantChild[tick],
                  "tick %llu child", (unsigned long long)tick);
        const bool isActive = wantTop[tick] == active;
        // Each output is written while its state holds it and reset on
        // the first tick it does not.
        const auto expect = [&](uint32_t input, bool on, bool wasOn) {
            if (on)
                CHECK_MSG(HasLine(lines, SetDouble(input, 1.0)),
                          "tick %llu: input %u is not written",
                          (unsigned long long)tick, input);
            else if (wasOn)
                CHECK_MSG(HasLine(lines, "reset " + std::to_string(input)),
                          "tick %llu: input %u is not reset",
                          (unsigned long long)tick, input);
            else
                CHECK(CountPrefix(lines, ("set " + std::to_string(input) + " ").c_str()) == 0 &&
                      !HasLine(lines, "reset " + std::to_string(input)));
        };
        const bool wasActive = wantTop[tick - 1] == active;
        expect(0, wantChild[tick] == s1, tick > 1 && wantChild[tick - 1] == s1);
        expect(1, wantChild[tick] == s2, tick > 1 && wantChild[tick - 1] == s2);
        expect(2, isActive, tick > 1 && wasActive);
        // The exit pulse: on for the tick Active is left.
        const bool exits = tick > 1 && wasActive && !isActive;
        const bool exited = tick > 2 && wantTop[tick - 2] == active &&
                            wantTop[tick - 1] != active;
        expect(3, exits, exited);
        CHECK(HasLine(lines, SetDouble(4, double(0.5f))));
        CHECK(CountPrefix(lines, "commit") == 1);
    }
    CheckCParity(built, 12, feed, b.d.label.c_str());
}

/// A second top-level machine is not the entry machine: the runtime
/// never runs it (runtime.h: GetActiveState is kNone for a machine whose
/// parent state is not active) and the outputs its states name stay off.
/// The compiler says so with an "unused-machine" warning.
void
TestSecondTopLevelMachine()
{
    DescBuilder b;
    b.d.label = "TwoMachines";
    b.d.rigInputCount = 2;
    const uint32_t first = b.Machine("First");
    const uint32_t a = b.State("A", first);
    const uint32_t second = b.Machine("Second");
    const uint32_t x = b.State("X", second);
    const uint32_t inA = b.LayerDrive("InA", 0, kHostKindDouble, 1, 0);
    const uint32_t inX = b.LayerDrive("InX", 1, kHostKindDouble, 1, 0);
    b.d.states[a].onUpdate = {inA};
    b.d.states[x].onUpdate = {inX};

    Built built;
    if (!Build(b.d, &built))
        return;
    CHECK(built.program->entryMachine == first);
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    runner->Tick();
    const std::vector<std::string> lines = runner->LastTickLines();
    CHECK(runner->GetActiveState(first) == a);
    CHECK(runner->GetActiveState(second) == kNone);
    CHECK(HasLine(lines, SetDouble(0, 1.0)));
    CHECK(CountPrefix(lines, "set 1 ") == 0);
    CHECK(built.diagnostics.size() == 1);
    CHECK(HasDiagnostic(built.diagnostics, Diagnostic::Severity::Warning,
                        "unused-machine"));
    for (const Diagnostic &d : built.diagnostics)
        CHECK(Mentions(d.message, "machine 'Second' is top-level"));
}

/// A brain with In channels and no source compiles with a "no-sources"
/// warning; nothing can push its channels, so each takes its default on
/// every tick.
void
TestNoSources()
{
    DescBuilder b;
    b.d.label = "NoSources";
    const uint32_t value = b.Slot("value", ValueType::Float);
    const uint32_t channel = b.Channel("Value", ValueType::Float, value);
    b.d.channels[channel].hasDefault = true;
    b.d.channels[channel].defaultValue = Value::Float(2.5f);
    Built built;
    if (!Build(b.d, &built))
        return;
    CHECK(HasDiagnostic(built.diagnostics, Diagnostic::Severity::Warning,
                        "no-sources"));
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    CHECK(!runner->Push(channel, 0, Value::Float(1)));
    runner->Tick();
    CHECK(runner->GetSlot(value) == Value::Float(2.5f));
    CheckCParity(built, 6, [](Runner *, uint64_t) {}, "NoSources");
}

// --- goals -------------------------------------------------------------------

/// Goals: the highest score * weight above zero wins and forces its
/// enter state; the current goal is kept for its commit time and while
/// nothing scores.
void
TestGoals()
{
    DescBuilder b;
    b.d.label = "Goals";
    const uint32_t script = b.Source("Script", SourceKind::Script, 0);
    const uint32_t chase = b.Slot("chase", ValueType::Float);
    const uint32_t flee = b.Slot("flee", ValueType::Float);
    const uint32_t chChase = b.Channel("Chase", ValueType::Float, chase);
    const uint32_t chFlee = b.Channel("Flee", ValueType::Float, flee);
    // The flee score goes through a node: a goal may read a wire.
    const uint32_t fleeScore = b.Node("FleeScore", "math.mul",
                                      {DescRef::Slot(flee),
                                       DescRef::Const(Value::Float(1))});
    const uint32_t machine = b.Machine("Main");
    const uint32_t wander = b.State("Wander", machine);
    const uint32_t chasing = b.State("Chasing", machine);
    const uint32_t fleeing = b.State("Fleeing", machine);
    b.Goal("Chase", DescRef::Slot(chase), chasing, 0.1); // commits 6 ticks
    b.Goal("Flee", DescRef::Node(fleeScore), fleeing, 0);

    Built built;
    if (!Build(b.d, &built))
        return;
    CHECK(built.program->goals[0].commitTicks == 6);

    const FeedFn feed = [&](Runner *r, uint64_t tick) {
        if (tick >= 2 && tick <= 8)
            CHECK(r->Push(chChase, script, Value::Float(0.5f)));
        if (tick >= 3 && tick <= 9)
            CHECK(r->Push(chFlee, script, Value::Float(0.9f)));
        if (tick == 9)
            CHECK(r->Push(chChase, script, Value::Float(1.0f)));
        if (tick == 12)
            CHECK(r->Push(chFlee, script, Value::Float(-1.0f)));
    };
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    for (uint64_t tick = 1; tick <= 14; ++tick) {
        feed(runner.get(), tick);
        runner->Tick();
        // Tick 2 picks Chase. Flee scores higher from tick 3 but Chase is
        // committed until tick 2 + 6. Flee commits for nothing, so the
        // better Chase of tick 9 takes over at once. Nothing scores after
        // (a negative score is no score): the goal and its state stay.
        uint32_t want = wander;
        if ((tick >= 2 && tick <= 7) || tick >= 9)
            want = chasing;
        else if (tick == 8)
            want = fleeing;
        CHECK_MSG(runner->GetActiveState(machine) == want,
                  "tick %llu: state %u, expected %u", (unsigned long long)tick,
                  runner->GetActiveState(machine), want);
        // A goal switch is not a transition.
        CHECK(runner->GetBrain().GetFiredTransitions().empty());
    }
    CheckCParity(built, 14, feed, "Goals");
}

// --- sensors -----------------------------------------------------------------

/// Sensors: queried every period, the answer lands one tick later with
/// its confidence, no answer leaves the slot alone. The C API converts
/// the answers both ways.
void
TestSensors()
{
    DescBuilder b;
    b.d.label = "Sensors";
    b.d.rigInputCount = 1;
    const uint32_t seen = b.Slot("seen", ValueType::Float3);
    const uint32_t heard = b.Slot("heard", ValueType::Bool);
    const uint32_t count = b.Slot("count", ValueType::Int);
    const uint32_t facing = b.Slot("facing", ValueType::Quatf);
    const uint32_t sure = b.Slot("sure", ValueType::Bool);
    const uint32_t recent = b.Slot("recent", ValueType::Bool);
    const uint32_t sight = b.Sensor("Sight", seen, 10);  // every 6 ticks
    const uint32_t hearing = b.Sensor("Hearing", heard, 60); // every tick
    const uint32_t counter = b.Sensor("Counter", count, 20); // every 3 ticks
    const uint32_t compass = b.Sensor("Compass", facing, 30); // every 2 ticks
    b.d.sensors[sight].range = 22.5;
    b.d.sensors[sight].fov = 95;
    b.d.sensors[sight].originInput = 0;
    b.d.sensors[sight].filterTags = {"enemy", "noise:loud"};
    b.d.sensors[hearing].kind = SensorKind::Hearing;
    b.d.sensors[counter].kind = SensorKind::Proximity;
    b.d.sensors[compass].kind = SensorKind::Raycast;
    const uint32_t confident =
        b.Node("Sure", "confident.float3",
               {DescRef::Slot(seen), DescRef::Const(Value::Float(0.5f))});
    const uint32_t fresh =
        b.Node("Recent", "fresh.float3",
               {DescRef::Slot(seen), DescRef::Const(Value::Float(0.05f))});
    b.SlotWrite(DescRef::Node(confident), sure);
    b.SlotWrite(DescRef::Node(fresh), recent);
    // The answers leave the brain again: an event carrying every result,
    // and the facing as a rotation on a matrix input.
    b.Event("Heard", DescRef::Slot(heard), {seen, heard, count, facing});
    b.RigBinding("Face", DescRef::Slot(facing), 0, kHostKindMatrix4d);

    Built built;
    if (!Build(b.d, &built))
        return;
    const Program &p = *built.program;
    CHECK(p.sensors[sight].periodTicks == 6 && p.sensors[hearing].periodTicks == 1);
    CHECK(p.sensors[counter].periodTicks == 3 && p.sensors[compass].periodTicks == 2);

    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    Brain &brain = runner->GetBrain();
    Value lastSeen = Value::Zero(ValueType::Float3);
    uint64_t lastSeenTick = 0;
    float lastConfidence = 1;
    for (uint64_t tick = 1; tick <= 40; ++tick) {
        runner->Tick();
        const std::vector<std::string> lines = runner->LastTickLines();
        // Queries go out in sensor order on the ticks their period divides.
        CHECK(CountPrefix(lines, "query 0 ") == (tick % 6 == 0 ? 1u : 0u));
        CHECK(CountPrefix(lines, "query 1 ") == 1);
        CHECK(CountPrefix(lines, "query 2 ") == (tick % 3 == 0 ? 1u : 0u));
        CHECK(CountPrefix(lines, "query 3 ") == (tick % 2 == 0 ? 1u : 0u));
        // The sight answer of tick 6 q lands on tick 6 q + 1; every third
        // query has no answer and changes nothing.
        if (tick % 6 == 1 && tick > 1) {
            const uint64_t query = (tick - 1) / 6 - 1;
            Value answer;
            float confidence = 0;
            if (SensorAnswer(sight, query, ValueType::Float3, &answer,
                             &confidence)) {
                lastSeen = answer;
                lastSeenTick = tick;
                lastConfidence = confidence;
            }
        }
        CHECK(brain.GetSlot(seen) == lastSeen);
        CHECK(brain.GetSlotMeta(seen).tick == lastSeenTick);
        CHECK(brain.GetSlotMeta(seen).confidence == lastConfidence);
        // The ops see that metadata: confident reads the confidence,
        // fresh the age (0.05 s is three ticks).
        CHECK(brain.GetSlot(sure) == Value::Bool(lastConfidence >= 0.5f));
        CHECK(brain.GetSlot(recent) ==
              Value::Bool(lastSeenTick != 0 &&
                          float(tick - lastSeenTick) * brain.GetDt() <= 0.05f));
    }
    CHECK(CountPrefix(runner->log.lines, "event ") > 3);
    CHECK(CountPrefix(runner->log.lines, "set 0 kind 4 ") > 10);

    CheckCParity(built, 40, [](Runner *, uint64_t) {}, "Sensors");

    // What a C host needs to answer the queries is all in the program.
    brain_program *c = brain_load(built.bytes.data(), built.bytes.size(), nullptr);
    CHECK(c);
    if (c) {
        CHECK(brain_program_sensor_count(c) == 4);
        CHECK(std::string(brain_program_sensor_label(c, sight)) == "Sight");
        CHECK(brain_program_sensor_kind(c, sight) == uint8_t(SensorKind::Sight));
        CHECK(brain_program_sensor_kind(c, hearing) == uint8_t(SensorKind::Hearing));
        CHECK(brain_program_sensor_kind(c, compass) == uint8_t(SensorKind::Raycast));
        CHECK(brain_program_sensor_range(c, sight) == 22.5f);
        CHECK(brain_program_sensor_fov(c, sight) == 95.0f);
        CHECK(brain_program_sensor_range(c, hearing) == 15.0f);
        CHECK(brain_program_sensor_origin_input(c, sight) == 0);
        CHECK(brain_program_sensor_origin_input(c, hearing) == BRAIN_NONE);
        CHECK(brain_program_sensor_result_type(c, sight) == BRAIN_FLOAT3);
        CHECK(brain_program_sensor_result_type(c, hearing) == BRAIN_BOOL);
        CHECK(brain_program_sensor_result_type(c, counter) == BRAIN_INT);
        CHECK(brain_program_sensor_result_type(c, compass) == BRAIN_QUATF);
        CHECK(brain_program_sensor_period_ticks(c, sight) == 6);
        CHECK(brain_program_sensor_period_ticks(c, compass) == 2);
        CHECK(brain_program_sensor_filter_tag_count(c, sight) == 2);
        CHECK(std::string(brain_program_sensor_filter_tag(c, sight, 0)) == "enemy");
        CHECK(std::string(brain_program_sensor_filter_tag(c, sight, 1)) ==
              "noise:loud");
        CHECK(brain_program_sensor_filter_tag(c, sight, 2) == nullptr);
        CHECK(brain_program_sensor_filter_tag_count(c, hearing) == 0);
        // Out of range and null.
        CHECK(brain_program_sensor_label(c, 4) == nullptr);
        CHECK(brain_program_sensor_kind(c, 4) == 0xff);
        CHECK(brain_program_sensor_range(c, 4) == 0.0f);
        CHECK(brain_program_sensor_fov(c, 4) == 0.0f);
        CHECK(brain_program_sensor_origin_input(c, 4) == BRAIN_NONE);
        CHECK(brain_program_sensor_result_type(c, 4) == 0xff);
        CHECK(brain_program_sensor_period_ticks(c, 4) == 0);
        CHECK(brain_program_sensor_filter_tag_count(c, 4) == 0);
        CHECK(brain_program_sensor_filter_tag(c, 4, 0) == nullptr);
        CHECK(brain_program_sensor_label(nullptr, 0) == nullptr);
        CHECK(brain_program_sensor_kind(nullptr, 0) == 0xff);
        CHECK(brain_program_sensor_range(nullptr, 0) == 0.0f);
        CHECK(brain_program_sensor_fov(nullptr, 0) == 0.0f);
        CHECK(brain_program_sensor_origin_input(nullptr, 0) == BRAIN_NONE);
        CHECK(brain_program_sensor_result_type(nullptr, 0) == 0xff);
        CHECK(brain_program_sensor_period_ticks(nullptr, 0) == 0);
        CHECK(brain_program_sensor_filter_tag_count(nullptr, 0) == 0);
        CHECK(brain_program_sensor_filter_tag(nullptr, 0, 0) == nullptr);
        CHECK(brain_program_tap_type(c, 0) == 0xff);
        CHECK(brain_program_tap_type(nullptr, 0) == 0xff);
    }
    brain_program_free(c);
}

/// A sensor answer of the wrong type, of no type at all, or with a NaN or
/// infinite component or confidence, is no answer: through the C++ Host
/// and through the C callbacks alike.
void
TestSensorRefusals()
{
    DescBuilder b;
    b.d.label = "SensorRefusals";
    const uint32_t seen = b.Slot("seen", ValueType::Float3);
    b.Sensor("Sight", seen, 60);
    Built built;
    if (!Build(b.d, &built))
        return;

    struct Answer {
        uint8_t type;
        int result;
    };
    static Answer answer;
    static unsigned presetType;
    static float answerY, answerConfidence;
    answerY = 2;
    answerConfidence = 0.5f;
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.query_sensor = [](void *, uint32_t, brain_value *result,
                           float *confidence) -> int {
        // The result arrives as the zero of the slot's type.
        presetType = result->type;
        result->type = answer.type;
        result->f[0] = 1;
        result->f[1] = answerY;
        result->f[2] = 3;
        result->f[3] = 4;
        result->i = 9;
        *confidence = answerConfidence;
        return answer.result;
    };
    brain_program *program =
        brain_load(built.bytes.data(), built.bytes.size(), nullptr);
    brain_instance *brain = brain_create(program, &host, 0, nullptr);
    CHECK(program && brain);
    if (brain) {
        const auto slotAfter = [&](uint8_t type, int result) {
            answer.type = type;
            answer.result = result;
            brain_tick(brain); // asks
            answer.result = 0;
            brain_tick(brain); // the answer, if any, has landed
            brain_value v;
            CHECK(brain_get_slot(brain, seen, &v));
            return FromC(v);
        };
        const Value zero = Value::Zero(ValueType::Float3);
        CHECK(slotAfter(BRAIN_FLOAT3, 0) == zero);  // the host said no
        CHECK(presetType == BRAIN_FLOAT3);
        CHECK(slotAfter(BRAIN_FLOAT, 1) == zero);   // not the slot's type
        CHECK(slotAfter(200, 1) == zero);           // not a type
        // Not finite, in a component or in the confidence.
        const float inf = std::numeric_limits<float>::infinity();
        const float nan = std::numeric_limits<float>::quiet_NaN();
        for (float bad : {nan, inf, -inf}) {
            answerY = bad;
            CHECK(slotAfter(BRAIN_FLOAT3, 1) == zero);
            answerY = 2;
            answerConfidence = bad;
            CHECK(slotAfter(BRAIN_FLOAT3, 1) == zero);
            answerConfidence = 0.5f;
        }
        // A good answer lands canonical: the stray i and f[3] are gone.
        CHECK(slotAfter(BRAIN_FLOAT3, 1) == Value::Float3(1, 2, 3));
    }
    brain_destroy(brain);
    brain_program_free(program);
}

// --- merge rules ---------------------------------------------------------------

/// program.h: a slot's merge rule is "how several writers in one tick
/// combine"; compile.h counts channels, taps, sensors, slot writes and
/// the manip held flag as writers and lets a merge rule allow several.
void
TestMergeRules()
{
    // Two slot writes into one slot: each rule combines them.
    {
        DescBuilder b;
        b.d.label = "MergeWrites";
        const uint32_t script = b.Source("Script", SourceKind::Script, 0);
        const uint32_t a = b.Slot("a", ValueType::Float);
        const uint32_t c = b.Slot("c", ValueType::Float);
        const uint32_t chA = b.Channel("A", ValueType::Float, a);
        const uint32_t chC = b.Channel("C", ValueType::Float, c);
        const uint32_t sum = b.Slot("sum", ValueType::Float, MergeRule::Sum);
        const uint32_t max = b.Slot("max", ValueType::Float, MergeRule::Max);
        const uint32_t any = b.Slot("any", ValueType::Bool, MergeRule::Or);
        const uint32_t positiveA = b.Node("PositiveA", "compare.greater",
                                          {DescRef::Slot(a)});
        const uint32_t positiveC = b.Node("PositiveC", "compare.greater",
                                          {DescRef::Slot(c)});
        for (uint32_t slot : {sum, max}) {
            b.SlotWrite(DescRef::Slot(a), slot);
            b.SlotWrite(DescRef::Slot(c), slot);
        }
        b.SlotWrite(DescRef::Node(positiveA), any);
        b.SlotWrite(DescRef::Node(positiveC), any);
        Built built;
        if (Build(b.d, &built)) {
            const FeedFn feed = [&](Runner *r, uint64_t tick) {
                Xorshift rng(tick);
                const float x = rng.Unit(3);
                const float y = rng.Unit(3);
                CHECK(r->Push(chA, script, Value::Float(x)));
                CHECK(r->Push(chC, script, Value::Float(y)));
            };
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            for (uint64_t tick = 1; runner && tick <= 20; ++tick) {
                feed(runner.get(), tick);
                runner->Tick();
                const float x = runner->GetSlot(a).f[0];
                const float y = runner->GetSlot(c).f[0];
                CHECK(runner->GetSlot(sum) == Value::Float(x + y));
                CHECK(runner->GetSlot(max) == Value::Float(x > y ? x : y));
                CHECK(runner->GetSlot(any) == Value::Bool(x > 0 || y > 0));
            }
            CheckCParity(built, 20, feed, "MergeWrites");
        }
        // Without a merge rule two writers are a compile error.
        b.d.slots[sum].merge = MergeRule::None;
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(b.d, &program, &diagnostics));
        CHECK(HasDiagnostic(diagnostics, Diagnostic::Severity::Error,
                            "slot-writers"));
    }

    // Two taps into one Bool slot with merge Or: "either foot touches".
    {
        DescBuilder b;
        b.d.label = "MergeTaps";
        b.d.rigOpOutputCount = 2;
        const uint32_t grounded = b.Slot("grounded", ValueType::Bool, MergeRule::Or);
        const uint32_t left = b.Tap("FootL", 0, ValueType::Bool, grounded);
        const uint32_t right = b.Tap("FootR", 1, ValueType::Bool, grounded);
        Built built;
        if (Build(b.d, &built)) {
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            if (runner) {
                CHECK(runner->Tap(left, Value::Bool(false)));
                CHECK(runner->Tap(right, Value::Bool(true)));
                runner->Tick();
                CHECK(runner->GetSlot(grounded) == Value::Bool(true));
                CHECK(runner->Tap(left, Value::Bool(true)));
                CHECK(runner->Tap(right, Value::Bool(false)));
                runner->Tick();
                CHECK(runner->GetSlot(grounded) == Value::Bool(true));
                CHECK(runner->Tap(left, Value::Bool(false)));
                CHECK(runner->Tap(right, Value::Bool(false)));
                runner->Tick();
                CHECK(runner->GetSlot(grounded) == Value::Bool(false));
            }
            CheckCParity(built, 12,
                         [&](Runner *r, uint64_t tick) {
                             CHECK(r->Tap(left, Value::Bool(tick % 3 == 0)));
                             if (tick % 4 != 0)
                                 CHECK(r->Tap(right, Value::Bool(tick % 2 == 0)));
                         },
                         "MergeTaps");
        }
    }

    // A channel and a slot write into one Float slot with merge Sum.
    {
        DescBuilder b;
        b.d.label = "MergeChannelAndWrite";
        const uint32_t script = b.Source("Script", SourceKind::Script, 0);
        const uint32_t total = b.Slot("total", ValueType::Float, MergeRule::Sum);
        const uint32_t ch = b.Channel("Total", ValueType::Float, total);
        b.SlotWrite(DescRef::Const(Value::Float(4)), total);
        Built built;
        if (Build(b.d, &built)) {
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            if (runner) {
                CHECK(runner->Push(ch, script, Value::Float(3)));
                runner->Tick();
                CHECK(runner->GetSlot(total) == Value::Float(7));
                // Unpushed, the channel still writes first, with its
                // default 0; the write adds to that.
                runner->Tick();
                CHECK(runner->GetSlot(total) == Value::Float(4));
            }
            CheckCParity(built, 10,
                         [&](Runner *r, uint64_t tick) {
                             if (tick % 2)
                                 CHECK(r->Push(ch, script, Value::Float(float(tick))));
                         },
                         "MergeChannelAndWrite");
        }
    }
}

// --- events ------------------------------------------------------------------

/// Event values: an Event channel fills an Event slot or a Bool slot, an
/// Event slot reaches logic through bool.fromEvent, and an Event ref is
/// not a Bool where one is asked for.
void
TestEventRefs()
{
    DescBuilder b;
    b.d.label = "Events";
    const uint32_t script = b.Source("Script", SourceKind::Script, 0);
    const uint32_t fire = b.Slot("fire", ValueType::Event);
    const uint32_t use = b.Slot("use", ValueType::Bool);
    const uint32_t count = b.Slot("count", ValueType::Float);
    const uint32_t out = b.Slot("out", ValueType::Bool);
    const uint32_t chFire = b.Channel("Fire", ValueType::Event, fire);
    const uint32_t chUse = b.Channel("Use", ValueType::Event, use);
    const uint32_t fired = b.Node("Fired", "bool.fromEvent", {DescRef::Slot(fire)});
    const uint32_t constant =
        b.Node("ConstEvent", "bool.fromEvent",
               {DescRef::Const(Value::Event(true))});
    const uint32_t held = b.Node("Held", "timer.elapsed", {DescRef::Node(fired)});
    b.SlotWrite(DescRef::Node(held), count);
    b.SlotWrite(DescRef::Node(constant), out);
    const uint32_t shot = b.Event("Shot", DescRef::Node(fired), {fire, use});
    const uint32_t used = b.Event("Used", DescRef::Slot(use));
    const uint32_t machine = b.Machine("Main");
    const uint32_t off = b.State("Off", machine);
    const uint32_t on = b.State("On", machine);
    b.Transition("TurnOn", off, on, DescRef::Node(fired));
    b.Transition("TurnOff", on, off, DescRef::Slot(use));
    // An Out channel of type Event over the Bool slot.
    const uint32_t chOut = b.Channel("Out", ValueType::Event, out,
                                     ChannelDirection::Out);

    Built built;
    if (!Build(b.d, &built))
        return;
    const FeedFn feed = [&](Runner *r, uint64_t tick) {
        if (tick == 2 || tick == 3 || tick == 7)
            CHECK(r->Push(chFire, script, Value::Event(true)));
        if (tick == 5)
            CHECK(r->Push(chUse, script, Value::Event(true)));
        if (tick == 6) // an event pushed as 0 does not fire
            CHECK(r->Push(chUse, script, Value::Event(false)));
    };
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    for (uint64_t tick = 1; tick <= 9; ++tick) {
        feed(runner.get(), tick);
        runner->Tick();
        const std::vector<std::string> lines = runner->LastTickLines();
        const bool firing = tick == 2 || tick == 3 || tick == 7;
        // The slot is 1 for exactly the tick after a push, in its type.
        CHECK(runner->GetSlot(fire) == Value::Event(firing));
        CHECK(runner->GetSlot(use) == Value::Bool(tick == 5));
        uint32_t want = off;
        if ((tick >= 2 && tick <= 4) || tick >= 7)
            want = on;
        CHECK_MSG(runner->GetActiveState(machine) == want, "tick %llu",
                  (unsigned long long)tick);
        // Rising edges: tick 2 (not 3, still true) and tick 7.
        CHECK(CountPrefix(lines, ("event " + std::to_string(shot) + " ").c_str()) ==
              (tick == 2 || tick == 7 ? 1u : 0u));
        CHECK(HasLine(lines, "event " + std::to_string(used)) == (tick == 5));
        CHECK(runner->GetSlot(out) == Value::Bool(true));
    }
    CheckCParity(built, 12, feed, "Events");

    // Through the C API the Out channel is listed as an event, and its
    // value is an event too, though its slot is a Bool.
    {
        brain_program *program =
            brain_load(built.bytes.data(), built.bytes.size(), nullptr);
        brain_instance *brain = brain_create(program, nullptr, 0, nullptr);
        CHECK(program && brain);
        if (brain) {
            brain_tick(brain);
            CHECK(brain_program_channel_is_out(program, chOut) == 1);
            CHECK(brain_program_channel_type(program, chOut) == BRAIN_EVENT);
            brain_value v;
            CHECK(brain_get_out_channel(brain, chOut, &v) && v.i == 1);
            CHECK(!brain_get_out_channel(brain, chFire, &v));
            CHECK(v.type == BRAIN_EVENT);
            CHECK(FromC(v) == Value::Event(true));
            brain_value slot;
            CHECK(brain_get_slot(brain, out, &slot) && slot.type == BRAIN_BOOL);
        }
        brain_destroy(brain);
        brain_program_free(program);
    }

    // An Event ref where a Bool is wanted is a compile error, for a guard
    // and for an event trigger alike; the validator agrees.
    {
        DescBuilder bad = b;
        bad.Transition("Bad", off, on, DescRef::Slot(fire));
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(bad.d, &program, &diagnostics));
        CHECK(HasDiagnostic(diagnostics, Diagnostic::Severity::Error,
                            "type-mismatch"));
    }
    {
        DescBuilder bad = b;
        bad.Event("Bad", DescRef::Slot(fire));
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(bad.d, &program, &diagnostics));
        CHECK(HasDiagnostic(diagnostics, Diagnostic::Severity::Error,
                            "type-mismatch"));
    }
    {
        Program changed = *built.program;
        changed.transitions[0].guard.kind = RefKind::Slot;
        changed.transitions[0].guard.index = fire;
        std::string error;
        CHECK(!ValidateProgram(changed, &error));
    }
}

// --- upstream minds ------------------------------------------------------------

/// A mind and a body compiled from two descs: the mind's Out channels
/// feed the body's In channels of the same label and type through an
/// upstream source. The same pair through the C API matches bit for bit.
void
TestUpstream()
{
    // The mind: a goal position in, Move and Jump out.
    DescBuilder m;
    m.d.label = "Mind";
    m.d.seed = 7;
    const uint32_t script = m.Source("Script", SourceKind::Script, 0);
    const uint32_t goal = m.Slot("goal", ValueType::Float2);
    const uint32_t moveOut = m.Slot("moveOut", ValueType::Float2);
    const uint32_t jumpOut = m.Slot("jumpOut", ValueType::Bool);
    const uint32_t speedOut = m.Slot("speedOut", ValueType::Float3);
    const uint32_t chGoal = m.Channel("Goal", ValueType::Float2, goal);
    const uint32_t half = m.Node("Half", "vec.scale2",
                                 {DescRef::Slot(goal),
                                  DescRef::Const(Value::Float(0.5f))});
    const uint32_t distance = m.Node("Distance", "vec.length2",
                                     {DescRef::Slot(goal)});
    const uint32_t far = m.Node("Far", "compare.greater",
                                {DescRef::Node(distance),
                                 DescRef::Const(Value::Float(1.5f))});
    m.SlotWrite(DescRef::Node(half), moveOut);
    m.SlotWrite(DescRef::Node(far), jumpOut);
    const uint32_t outMove = m.Channel("Move", ValueType::Float2, moveOut,
                                       ChannelDirection::Out);
    m.Channel("Jump", ValueType::Event, jumpOut, ChannelDirection::Out);
    // Same label as a body channel but another type: not linked.
    m.Channel("VerticalSpeed", ValueType::Float3, speedOut,
              ChannelDirection::Out);

    // The body: the example, its Ai source fed by the mind.
    ExampleBrain e = BuildExampleBrain();
    e.desc.sources[e.ai].upstream = true;

    Built mind, body;
    if (!Build(m.d, &mind) || !Build(e.desc, &body))
        return;
    CHECK(body.program->sources[e.ai].upstream);

    // C++ pair.
    HostLog mindLog, bodyLog;
    mindLog.Bind(*mind.program);
    bodyLog.Bind(*body.program);
    LogHost mindHost(&mindLog), bodyHost(&bodyLog);
    std::string error;
    auto cppMind = Brain::Create(mind.program, &mindHost, mind.program->seed,
                                 &error);
    auto cppBody = Brain::Create(body.program, &bodyHost, body.program->seed,
                                 &error);
    CHECK(cppMind && cppBody);
    if (!cppMind || !cppBody)
        return;
    CHECK(!cppBody->SetUpstream(e.player, cppMind.get(), &error));
    CHECK(Contains(error, "not an upstream source"));
    CHECK(cppBody->SetUpstream(e.ai, cppMind.get(), &error));
    // A mind with no matching out channel is refused.
    CHECK(!cppBody->SetUpstream(e.ai, cppBody.get(), &error));
    CHECK(Contains(error, "no out channel"));
    CHECK(cppBody->SetUpstream(e.ai, cppMind.get(), &error));

    // C pair.
    HostLog cMindLog, cBodyLog;
    cMindLog.Bind(*mind.program);
    cBodyLog.Bind(*body.program);
    brain_program *cMindProgram =
        brain_load(mind.bytes.data(), mind.bytes.size(), nullptr);
    brain_program *cBodyProgram =
        brain_load(body.bytes.data(), body.bytes.size(), nullptr);
    const brain_host cMindHost = cHost::Make(&cMindLog);
    const brain_host cBodyHost = cHost::Make(&cBodyLog);
    brain_instance *cMind = brain_create(cMindProgram, &cMindHost,
                                         brain_program_seed(cMindProgram),
                                         nullptr);
    brain_instance *cBody = brain_create(cBodyProgram, &cBodyHost,
                                         brain_program_seed(cBodyProgram),
                                         nullptr);
    CHECK(cMind && cBody);
    if (cMind && cBody) {
        char *cError = nullptr;
        CHECK(!brain_set_upstream(cBody, e.player, cMind, &cError));
        CHECK(cError && Contains(cError, "not an upstream source"));
        brain_free_string(cError);
        CHECK(brain_set_upstream(cBody, e.ai, cMind, nullptr));
        CHECK(brain_program_channel_is_out(cMindProgram, outMove) == 1);
        CHECK(brain_program_find_channel(cMindProgram, "Move") == outMove);

        const auto snapshotOf = [](const brain_instance *brain) {
            std::vector<uint8_t> bytes(brain_snapshot(brain, nullptr, 0));
            brain_snapshot(brain, bytes.data(), bytes.size());
            return bytes;
        };
        const auto cppSnapshotOf = [](const Brain &brain) {
            std::vector<uint8_t> bytes(brain.Snapshot(nullptr, 0));
            brain.Snapshot(bytes.data(), bytes.size());
            return bytes;
        };
        for (uint64_t tick = 1; tick <= 40; ++tick) {
            // The mind's goal: near until tick 9, far on ticks 10..12
            // (which makes it ask for a jump), near again after. The
            // player overrides Move on ticks 20..24 and the link is cut
            // from tick 30.
            const Value goalValue =
                tick >= 10 && tick <= 12 ? Value::Float2(2, 0)
                                         : Value::Float2(0.5f, 0.25f);
            const brain_value cGoal = ToC(goalValue);
            CHECK(cppMind->PushInput(chGoal, script, goalValue));
            CHECK(brain_push_input_from(cMind, chGoal, script, &cGoal));
            if (tick >= 20 && tick <= 24) {
                const brain_value cMove = ToC(Value::Float2(-1, 0));
                CHECK(cppBody->PushInput(e.chMove, e.player, Value::Float2(-1, 0)));
                CHECK(brain_push_input_from(cBody, e.chMove, e.player, &cMove));
            }
            if (tick == 30) {
                CHECK(cppBody->SetUpstream(e.ai, nullptr, &error));
                CHECK(brain_set_upstream(cBody, e.ai, nullptr, nullptr));
            }
            const brain_value contact = ToC(Value::Bool(true));
            CHECK(cppBody->FeedTap(e.tapFootL, Value::Bool(true)));
            CHECK(brain_feed_tap(cBody, e.tapFootL, &contact));

            // The mind ticks first; the body then samples its outputs of
            // this same step.
            cppMind->Tick();
            cppBody->Tick();
            brain_tick(cMind);
            brain_tick(cBody);

            Value published;
            CHECK(cppMind->GetOutChannel(outMove, &published));
            CHECK(published == Value::Float2(goalValue.f[0] * 0.5f,
                                             goalValue.f[1] * 0.5f));
            // The body's Move: the mind's (from the Ai source), unless
            // the higher-priority player pushed or the link is cut.
            Value wantMove = published;
            uint32_t wantSource = e.ai;
            if (tick >= 20 && tick <= 24) {
                wantMove = Value::Float2(-1, 0);
                wantSource = e.player;
            } else if (tick >= 30) {
                wantMove = Value::Zero(ValueType::Float2);
                wantSource = kNone;
            }
            CHECK_MSG(cppBody->GetSlot(e.move) == wantMove, "tick %llu",
                      (unsigned long long)tick);
            CHECK(cppBody->GetSlotMeta(e.move).source == wantSource);
            // The mind's Bool jump slot arrives as the body's Jump event
            // on the same step, for as long as the mind holds it.
            CHECK(cppBody->GetSlot(e.jump) ==
                  Value::Bool(tick >= 10 && tick <= 12));
            // The body jumps on tick 10 and stays for its minimum time.
            uint32_t wantState = e.ground;
            if (tick >= 10 && tick <= 18)
                wantState = e.jumpState;
            if (tick < 19)
                CHECK(cppBody->GetActiveState(e.machine) == wantState);
            // The Float3 "VerticalSpeed" of the mind did not reach the
            // body's Float channel of that label.
            CHECK(cppBody->GetSlot(e.verticalSpeed) == Value::Float(0));

            CHECK(snapshotOf(cMind) == cppSnapshotOf(*cppMind));
            CHECK_MSG(snapshotOf(cBody) == cppSnapshotOf(*cppBody),
                      "tick %llu: the C body differs", (unsigned long long)tick);
            brain_value cPublished;
            CHECK(brain_get_out_channel(cMind, outMove, &cPublished));
            CHECK(FromC(cPublished) == published);
        }
        CHECK(mindLog.lines == cMindLog.lines);
        CHECK(bodyLog.lines == cBodyLog.lines);
    }
    brain_destroy(cBody);
    brain_destroy(cMind);
    brain_program_free(cBodyProgram);
    brain_program_free(cMindProgram);
}

// --- outputs sharing a rig input -------------------------------------------------

/// Outputs that write one rig host input must be of one output kind,
/// agree on the input's host kind and, for rig bindings, on the value
/// type. The compiler refuses anything else, naming both outputs, and so
/// do ValidateProgram and Brain::Create for a program from elsewhere.
void
TestSharedRigInput()
{
    // Two bindings on one input that agree blend by weight.
    {
        DescBuilder b;
        b.d.label = "SharedInput";
        b.d.rigInputCount = 1;
        b.RigBinding("A", DescRef::Const(Value::Float(2)), 0, kHostKindDouble);
        b.RigBinding("B", DescRef::Const(Value::Float(4)), 0, kHostKindDouble);
        Built built;
        if (Build(b.d, &built)) {
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            if (runner) {
                runner->Tick();
                CHECK(HasLine(runner->LastTickLines(), SetDouble(0, 3.0)));
            }
        }
    }
    // Several layer drives on one input stay legal: the largest is written.
    {
        DescBuilder b;
        b.d.label = "SharedLayer";
        b.d.rigInputCount = 1;
        b.LayerDrive("Low", 0, kHostKindDouble, 0.25, 0);
        b.LayerDrive("High", 0, kHostKindDouble, 0.75, 0);
        Built built;
        if (Build(b.d, &built)) {
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            if (runner) {
                runner->Tick();
                CHECK(HasLine(runner->LastTickLines(), SetDouble(0, 0.75)));
            }
        }
    }
    // \p desc must fail to compile with an error of \p code that names
    // both outputs.
    const auto refused = [](const BrainDesc &desc, const char *code,
                            const char *first, const char *second) {
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK_MSG(!Compile(desc, &program, &diagnostics), "'%s' compiles",
                  desc.label.c_str());
        bool named = false;
        for (const Diagnostic &d : diagnostics)
            named |= d.severity == Diagnostic::Severity::Error && d.code == code &&
                     Mentions(d.message, first) && Mentions(d.message, second);
        CHECK_MSG(named, "'%s': no '%s' error names %s and %s",
                  desc.label.c_str(), code, first, second);
    };
    // Two bindings that disagree on the input's kind: a double and a
    // vec3d cannot be one input.
    {
        DescBuilder b;
        b.d.label = "SharedInputKinds";
        b.d.rigInputCount = 1;
        b.RigBinding("Scalar", DescRef::Const(Value::Float(2)), 0, kHostKindDouble);
        b.RigBinding("Vector", DescRef::Const(Value::Float3(1, 2, 3)), 0,
                     kHostKindVec3d);
        refused(b.d, "type-mismatch", "'Scalar'", "'Vector'");
    }
    // Two bindings that agree on the kind but not on the value type: a
    // translation and a rotation of one matrix could not blend.
    {
        DescBuilder b;
        b.d.label = "SharedInputTypes";
        b.d.rigInputCount = 1;
        b.RigBinding("Move", DescRef::Const(Value::Float3(1, 2, 3)), 0,
                     kHostKindMatrix4d);
        b.RigBinding("Turn", DescRef::Const(Value::Quatf(0, 0, 0, 1)), 0,
                     kHostKindMatrix4d);
        refused(b.d, "type-mismatch", "'Move'", "'Turn'");
    }
    // A binding and a layer drive on one input: output kinds may not
    // share an input.
    {
        DescBuilder b;
        b.d.label = "SharedInputOutputKinds";
        b.d.rigInputCount = 1;
        b.RigBinding("Binding", DescRef::Const(Value::Float(2)), 0,
                     kHostKindDouble);
        b.LayerDrive("Layer", 0, kHostKindDouble, 0.25, 0);
        refused(b.d, "shared-rig-input", "'Binding'", "'Layer'");
    }
    // A binding and a locomotion root on one input.
    {
        DescBuilder b;
        b.d.label = "SharedInputRoot";
        b.d.rigInputCount = 1;
        b.RigBinding("Binding", DescRef::Const(Value::Float3(1, 2, 3)), 0,
                     kHostKindVec3d);
        const uint32_t root =
            b.Locomotion("Root", DescRef::Const(Value::Float2(1, 0)));
        b.d.outputs[root].mode = LocomotionMode::Procedural;
        b.d.outputs[root].rootInput = 0;
        b.d.outputs[root].rootHostKind = kHostKindVec3d;
        refused(b.d, "shared-rig-input", "'Binding'", "'Root'");
    }
    // A program from elsewhere: a compiled one edited into each conflict
    // is refused by ValidateProgram, by WriteProgram and by Create.
    {
        DescBuilder b;
        b.d.label = "SharedInputForeign";
        b.d.rigInputCount = 2;
        b.RigBinding("A", DescRef::Const(Value::Float(2)), 0, kHostKindDouble);
        b.RigBinding("B", DescRef::Const(Value::Float(4)), 1, kHostKindDouble);
        Built built;
        if (Build(b.d, &built)) {
            const auto foreign = [&](void (*edit)(Program &), const char *want) {
                Program changed = *built.program;
                edit(changed);
                std::string error;
                CHECK(!ValidateProgram(changed, &error));
                CHECK_MSG(Contains(error, want) && Contains(error, "'A'") &&
                              Contains(error, "'B'"),
                          "%s", error.c_str());
                std::vector<uint8_t> bytes;
                CHECK(!WriteProgram(changed, &bytes, nullptr));
                error.clear();
                CHECK(!Brain::Create(std::make_shared<const Program>(changed),
                                     nullptr, &error));
                CHECK_MSG(Contains(error, want), "%s", error.c_str());
            };
            foreign([](Program &p) {
                        p.outputs[1].rigInput = 0;
                        p.outputs[1].hostKind = kHostKindFloat;
                    },
                    "disagree on its kind");
            foreign([](Program &p) {
                        p.outputs[1].rigInput = 0;
                        p.outputs[1].kind = OutputKind::LayerDrive;
                    },
                    "different output kinds");
            foreign([](Program &p) {
                        p.outputs[0].hostKind = kHostKindMatrix4d;
                        p.outputs[0].source.constant = Value::Float3(1, 2, 3);
                        p.outputs[1].rigInput = 0;
                        p.outputs[1].hostKind = kHostKindMatrix4d;
                        p.outputs[1].source.constant = Value::Quatf(0, 0, 0, 1);
                    },
                    "cannot blend");
        }
    }
}

/// A Procedural locomotion writes its velocity to the root input. The
/// velocity is a Float3, so hostKinds.h allows a vec3d, vec3f or
/// matrix4d root and nothing else; the compiler refuses any other kind.
void
TestLocomotionRoot()
{
    const auto run = [](uint8_t rootKind, bool *compiled, size_t *sets) {
        DescBuilder b;
        b.d.label = "ProceduralRoot";
        b.d.rigInputCount = 2;
        const uint32_t root =
            b.Locomotion("Root", DescRef::Const(Value::Float2(1, 0)));
        b.d.outputs[root].mode = LocomotionMode::Procedural;
        b.d.outputs[root].rootInput = 1;
        b.d.outputs[root].rootHostKind = rootKind;
        Program program;
        std::vector<Diagnostic> diagnostics;
        *compiled = Compile(b.d, &program, &diagnostics);
        *sets = 0;
        if (!*compiled)
            return;
        auto runner =
            CppRunner::Create(std::make_shared<const Program>(program), 0);
        CHECK(runner);
        if (!runner)
            return;
        runner->Tick();
        const std::vector<std::string> lines = runner->LastTickLines();
        *sets = CountPrefix(lines, "set 1 ");
        // Procedural drives the rig, not a capsule.
        CHECK(CountPrefix(lines, "capsule ") == 0);
    };
    bool compiled = false;
    size_t sets = 0;
    // A vec3 root takes the accel-limited velocity.
    run(kHostKindVec3d, &compiled, &sets);
    CHECK(compiled && sets == 1);
    run(kHostKindVec3f, &compiled, &sets);
    CHECK(compiled && sets == 1);

    // A matrix4d root takes it as a translation.
    run(kHostKindMatrix4d, &compiled, &sets);
    CHECK(compiled && sets == 1);
    // Anything else cannot take a velocity.
    for (uint8_t kind : {kHostKindDouble, kHostKindFloat, kHostKindBool,
                         kHostKindInt, kHostKindToken, kHostKindVec3i,
                         kHostKindVec3dArray, uint8_t(200)}) {
        run(kind, &compiled, &sets);
        CHECK_MSG(!compiled, "root kind %u compiles", unsigned(kind));
    }
    // The refusal is a type mismatch naming the output, in every mode.
    for (LocomotionMode mode : {LocomotionMode::Procedural, LocomotionMode::Capsule,
                                LocomotionMode::RootMotion, LocomotionMode::Learned}) {
        DescBuilder b;
        b.d.rigInputCount = 2;
        const uint32_t root =
            b.Locomotion("Root", DescRef::Const(Value::Float2(1, 0)));
        b.d.outputs[root].mode = mode;
        b.d.outputs[root].rootInput = 1;
        b.d.outputs[root].rootHostKind = kHostKindDouble;
        Program program;
        std::vector<Diagnostic> diagnostics;
        CHECK(!Compile(b.d, &program, &diagnostics));
        bool named = false;
        for (const Diagnostic &d : diagnostics)
            named |= d.code == "type-mismatch" && Mentions(d.message, "'Root'") &&
                     Mentions(d.message, "vec3d, vec3f or matrix4d");
        CHECK(named);
    }
    // The matrix root through the file and the C API: the velocity sits
    // in the translation row.
    {
        DescBuilder b;
        b.d.label = "ProceduralMatrixRoot";
        b.d.rigInputCount = 2;
        const uint32_t script = b.Source("Script", SourceKind::Script, 0);
        const uint32_t move = b.Slot("move", ValueType::Float2);
        const uint32_t chMove = b.Channel("Move", ValueType::Float2, move);
        const uint32_t root = b.Locomotion("Root", DescRef::Slot(move));
        b.d.outputs[root].mode = LocomotionMode::Procedural;
        b.d.outputs[root].rootInput = 1;
        b.d.outputs[root].rootHostKind = kHostKindMatrix4d;
        b.d.outputs[root].maxSpeed = 2;
        b.d.outputs[root].maxAccel = 1000;
        Built built;
        if (Build(b.d, &built)) {
            auto runner = CppRunner::Create(built.program, 0);
            CHECK(runner);
            if (runner) {
                CHECK(runner->Push(chMove, script, Value::Float2(0.5f, -0.25f)));
                runner->Tick();
                double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                m[12] = double(0.5f * 2.0f);
                m[14] = double(-0.25f * 2.0f);
                CHECK(HasLine(runner->LastTickLines(),
                              "set 1 kind 4 " + Hex(m, sizeof(m))));
            }
            CheckCParity(built, 8,
                         [&](Runner *r, uint64_t tick) {
                             if (tick != 5)
                                 CHECK(r->Push(chMove, script,
                                               Value::Float2(0.125f * float(tick),
                                                             -0.5f)));
                         },
                         "ProceduralMatrixRoot");
        }
    }
}

/// runtime.h: Restore is "false, changing nothing, for bytes from
/// another program or build".
void
TestSnapshotOfAnotherProgram()
{
    const ExampleBrain a = BuildExampleBrain();
    // Another program: other constants and another initial state.
    ExampleBrain b = BuildExampleBrain();
    b.desc.outputs[b.crouch].value = 0.9;
    b.desc.states[b.jumpState].minDuration = 0.5;
    b.desc.machines[b.machine].initialState = b.land;
    // A third whose tables have other sizes.
    ExampleBrain c = BuildExampleBrain();
    c.desc.slots.push_back(c.desc.slots[c.footR]);
    c.desc.slots.back().label = "extra";

    Built builtA, builtB, builtC;
    if (!Build(a.desc, &builtA) || !Build(b.desc, &builtB) ||
        !Build(c.desc, &builtC))
        return;
    CHECK(builtA.bytes != builtB.bytes);
    auto runnerA = CRunner::Create(builtA.bytes, *builtA.program, 42);
    auto runnerB = CRunner::Create(builtB.bytes, *builtB.program, 42);
    auto runnerC = CRunner::Create(builtC.bytes, *builtC.program, 42);
    CHECK(runnerA && runnerB && runnerC);
    if (!runnerA || !runnerB || !runnerC)
        return;
    runnerA->Tick();
    const std::vector<uint8_t> snapshot = runnerA->Snapshot();
    // Tables of another size are caught.
    CHECK(!runnerC->Restore(snapshot));
    // So is a program whose tables have the same sizes and whose content
    // differs: the snapshot carries a hash of the program's bytes.
    const std::vector<uint8_t> before = runnerB->Snapshot();
    CHECK(!runnerB->Restore(snapshot));
    CHECK(runnerB->Snapshot() == before);
    CHECK(runnerB->GetActiveState(b.machine) == b.land);
    // Through the C++ runtime too, and the same program loaded twice
    // still exchanges snapshots, between the C API and C++ as well.
    auto cppB = CppRunner::Create(builtB.program, 42);
    auto cppA = CppRunner::Create(builtA.program, 42);
    auto twinA = CRunner::Create(builtA.bytes, *builtA.program, 42);
    CHECK(cppA && cppB && twinA);
    if (!cppA || !cppB || !twinA)
        return;
    CHECK(!cppB->Restore(snapshot));
    CHECK(cppA->Restore(snapshot));
    CHECK(twinA->Restore(snapshot));
    CHECK(cppA->Snapshot() == snapshot && twinA->Snapshot() == snapshot);
}

// --- taps and slot metadata --------------------------------------------------------

/// A tap's confidence and age reach the ops that read its slot, and the
/// reduce rules combine several feeds of one tap.
void
TestTapMetadata()
{
    DescBuilder b;
    b.d.label = "TapMeta";
    b.d.rigOpOutputCount = 4;
    const uint32_t depth = b.Slot("depth", ValueType::Float);
    const uint32_t anyContact = b.Slot("anyContact", ValueType::Bool);
    const uint32_t allContact = b.Slot("allContact", ValueType::Bool);
    const uint32_t deepest = b.Slot("deepest", ValueType::Float);
    const uint32_t sure = b.Slot("sure", ValueType::Bool);
    const uint32_t unsure = b.Slot("unsure", ValueType::Bool);
    const uint32_t recent = b.Slot("recent", ValueType::Bool);
    const uint32_t tapDepth = b.Tap("Depth", 0, ValueType::Float, depth);
    b.d.taps[tapDepth].confidence = 0.5f;
    b.d.taps[tapDepth].reduce = TapReduce::Min;
    const uint32_t tapAny = b.Tap("Any", 1, ValueType::Bool, anyContact);
    b.d.taps[tapAny].reduce = TapReduce::Any;
    const uint32_t tapAll = b.Tap("All", 2, ValueType::Bool, allContact);
    b.d.taps[tapAll].reduce = TapReduce::All;
    const uint32_t tapMax = b.Tap("Deepest", 3, ValueType::Float, deepest);
    b.d.taps[tapMax].reduce = TapReduce::Max;
    b.SlotWrite(DescRef::Node(b.Node("Sure", "confident.float",
                                     {DescRef::Slot(depth),
                                      DescRef::Const(Value::Float(0.4f))})),
                sure);
    b.SlotWrite(DescRef::Node(b.Node("Unsure", "confident.float",
                                     {DescRef::Slot(depth),
                                      DescRef::Const(Value::Float(0.6f))})),
                unsure);
    b.SlotWrite(DescRef::Node(b.Node("Recent", "fresh.float",
                                     {DescRef::Slot(depth),
                                      DescRef::Const(Value::Float(0.04f))})),
                recent);

    Built built;
    if (!Build(b.d, &built))
        return;
    const FeedFn feed = [&](Runner *r, uint64_t tick) {
        if (tick == 3) {
            // An array output feeds one value per element.
            for (float v : {0.5f, -0.25f, 0.75f}) {
                CHECK(r->Tap(tapDepth, Value::Float(v)));
                CHECK(r->Tap(tapMax, Value::Float(v)));
            }
            for (bool v : {false, true, false}) {
                CHECK(r->Tap(tapAny, Value::Bool(v)));
                CHECK(r->Tap(tapAll, Value::Bool(v)));
            }
        }
        if (tick == 8)
            for (bool v : {true, true}) {
                CHECK(r->Tap(tapAny, Value::Bool(v)));
                CHECK(r->Tap(tapAll, Value::Bool(v)));
            }
    };
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    for (uint64_t tick = 1; tick <= 10; ++tick) {
        feed(runner.get(), tick);
        runner->Tick();
        const bool fed = tick >= 3;
        CHECK(runner->GetSlot(depth) == Value::Float(fed ? -0.25f : 0.0f));
        CHECK(runner->GetSlot(deepest) == Value::Float(fed ? 0.75f : 0.0f));
        CHECK(runner->GetSlot(anyContact) == Value::Bool(fed));
        CHECK(runner->GetSlot(allContact) == Value::Bool(tick >= 8));
        // Before the first feed the slot has the default confidence 1;
        // after, the tap's 0.5.
        CHECK(runner->GetSlot(sure) == Value::Bool(true));
        CHECK(runner->GetSlot(unsure) == Value::Bool(!fed));
        // Fed for tick 3: its age is 0 there and grows by one a tick;
        // 0.04 s is 2.4 ticks. Before the first feed the slot was never
        // written, which is infinitely old: not fresh.
        CHECK_MSG(runner->GetSlot(recent) == Value::Bool(tick >= 3 && tick <= 5),
                  "tick %llu", (unsigned long long)tick);
    }
    CheckCParity(built, 12, feed, "TapMeta");
}

// --- direct manipulation -------------------------------------------------------------

/// A drag overrides the brain's write, the manip held slot tells the
/// logic, and the release blends back; the same through the C API.
void
TestDrag()
{
    DescBuilder b;
    b.d.label = "Drag";
    b.d.rigInputCount = 3;
    b.d.manipReleaseBlend = 0.05; // 3 ticks
    const uint32_t held = b.Slot("held", ValueType::Bool);
    b.d.manipHeldSlot = held;
    b.RigBinding("Reach", DescRef::Const(Value::Float(1)), 0, kHostKindDouble);
    // While a drag is held the brain mutes its own layer.
    const uint32_t notHeld = b.Node("NotHeld", "bool.not", {DescRef::Slot(held)});
    const uint32_t weight = b.Node("Weight", "math.select",
                                   {DescRef::Node(notHeld),
                                    DescRef::Const(Value::Float(1)),
                                    DescRef::Const(Value::Float(0))});
    const uint32_t layer = b.LayerDrive("Layer", 1, kHostKindFloat, 1, 0);
    b.d.outputs[layer].source = DescRef::Node(weight);

    Built built;
    if (!Build(b.d, &built))
        return;
    CHECK(built.program->manipReleaseBlendTicks == 3);
    const FeedFn feed = [&](Runner *r, uint64_t tick) {
        if (tick >= 3 && tick <= 5)
            CHECK(r->Drag(0, Value::Float(4), true));
        if (tick == 6)
            CHECK(r->Drag(0, Value(), false));
        // Input 2 is written by no output: a drag alone drives it.
        if (tick == 4)
            CHECK(r->Drag(2, Value::Float3(1, 2, 3), true));
        if (tick == 5)
            CHECK(r->Drag(2, Value(), false));
        // A drag of a value the input's kind cannot take is refused.
        if (tick == 2) {
            CHECK(!r->Drag(0, Value::Float3(1, 2, 3), true));
            CHECK(!r->Drag(0, Value::Float2(1, 2), true));
        }
    };
    auto runner = CppRunner::Create(built.program, 0);
    CHECK(runner);
    if (!runner)
        return;
    for (uint64_t tick = 1; tick <= 12; ++tick) {
        feed(runner.get(), tick);
        runner->Tick();
        const std::vector<std::string> lines = runner->LastTickLines();
        // Held on ticks 3..5; released on 6 with a 3-tick blend: 6 and 7
        // write lerp(4, 1, k / 3), tick 8 the brain's own value.
        float want = 1;
        if (tick >= 3 && tick <= 5)
            want = 4;
        else if (tick == 6)
            want = 4.0f + (1.0f - 4.0f) * (1.0f / 3.0f);
        else if (tick == 7)
            want = 4.0f + (1.0f - 4.0f) * (2.0f / 3.0f);
        CHECK_MSG(HasLine(lines, SetDouble(0, double(want))), "tick %llu",
                  (unsigned long long)tick);
        // The held flag is set at the end of the tick that sampled the
        // drag, so the logic reads it one tick later.
        CHECK(runner->GetSlot(held) == Value::Bool(tick >= 3 && tick <= 5));
        const float layerWant = tick >= 4 && tick <= 6 ? 0.0f : 1.0f;
        CHECK_MSG(HasLine(lines, "set 1 kind 1 " +
                                     Hex(&layerWant, sizeof(layerWant))),
                  "tick %llu layer", (unsigned long long)tick);
        // The drag-only input: the dragged value while held and through
        // the release blend (ticks 5, 6), then one reset on tick 7.
        const double dragged[3] = {1, 2, 3};
        if (tick >= 4 && tick <= 6)
            CHECK(HasLine(lines, "set 2 kind 6 " + Hex(dragged, sizeof(dragged))));
        else if (tick == 7)
            CHECK(HasLine(lines, "reset 2"));
        else
            CHECK(CountPrefix(lines, "set 2 ") == 0 && !HasLine(lines, "reset 2"));
        CHECK(CountPrefix(lines, "commit") == 1);
    }
    CheckCParity(built, 14, feed, "Drag");
}

} // namespace

int
main()
{
    TestEveryOp();
    TestOpVersion();
    TestNestedMachines(true);
    TestNestedMachines(false);
    TestSecondTopLevelMachine();
    TestNoSources();
    TestGoals();
    TestSensors();
    TestSensorRefusals();
    TestMergeRules();
    TestEventRefs();
    TestUpstream();
    TestSharedRigInput();
    TestLocomotionRoot();
    TestSnapshotOfAnotherProgram();
    TestTapMetadata();
    TestDrag();
    return Finish("brainE2ECrossCheck");
}
