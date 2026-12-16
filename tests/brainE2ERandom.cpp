// Random brains, fixed seeds. Each BrainDesc is drawn from a generator
// that mostly follows the rules and sometimes breaks one, so many
// compile and the rest must be refused with a diagnostic. For every desc
// the compiler accepts:
//   - the .brainexec round-trips and reads back equal, field by field;
//   - Brain::Create and brain_create accept it: the compiler never emits
//     what the runtime refuses;
//   - 40 ticks of random inputs, taps and drags give the same host calls
//     and the same snapshot bytes through the C++ runtime and the C API;
//   - a snapshot restores to itself, and a rollback to tick 20 replays
//     ticks 21..40 bit for bit: the same snapshots, the same host calls
//     (plus the resets that undo the abandoned ticks' rig writes on the
//     first tick), and after every tick the same rig inputs set to the
//     same bytes as the straight run left.
// Run under the sanitizers this is also the memory-safety check of the
// compiler, the file format and the tick on programs nobody hand-wrote.
#include "cRunner.h"
#include "e2eSupport.h"
#include "exampleBrain.h"
#include "programCompare.h"

#include "brainBinary/binary.h"
#include "brainOps/ops.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace e2e;

namespace {

const uint32_t kRigInputs = 6;
const uint32_t kRigOpOutputs = 4;
const uint64_t kTicks = 40;
const uint64_t kRollbackTick = 20;

/// Draws for the generator and the input script, one per statement.
struct Random {
    Xorshift rng;

    explicit Random(uint64_t seed) : rng(seed) {}

    /// Uniform in [0, n); 0 for n = 0.
    uint32_t
    Below(uint32_t n)
    {
        return n ? uint32_t(rng.Next() % n) : 0;
    }

    bool
    Chance(uint32_t percent)
    {
        return Below(100) < percent;
    }

    ValueType
    Type()
    {
        return ValueType(Below(kValueTypeCount));
    }

    Value
    Of(ValueType type)
    {
        const float a = rng.Unit(2);
        const float b = rng.Unit(2);
        const float c = rng.Unit(2);
        const uint32_t n = Below(11);
        switch (type) {
        case ValueType::Bool: return Value::Bool(n & 1);
        case ValueType::Event: return Value::Event(n & 1);
        case ValueType::Int: return Value::Int(int32_t(n) - 5);
        case ValueType::Float: return Value::Float(a);
        case ValueType::Float2: return Value::Float2(a, b);
        case ValueType::Float3: return Value::Float3(a, b, c);
        default:
            return n & 1 ? Value::Quatf(0, 0, 0, 1) : Value::Quatf(1, 0, 0, 0);
        }
    }
};

/// Builds one random BrainDesc.
class Generator {
public:
    explicit Generator(uint64_t seed) : _r(seed) {}

    BrainDesc
    Make()
    {
        _b.d.label = "random";
        _b.d.tickRate = _r.Chance(80) ? 60 : (_r.Chance(50) ? 30 : 120);
        _b.d.seed = _r.rng.Next();
        _b.d.rigInputCount = kRigInputs;
        _b.d.rigOpOutputCount = kRigOpOutputs;
        _b.d.manipReleaseBlend = _r.Chance(50) ? 0.05 : 0;
        Slots();
        Sources();
        Channels();
        Nodes();
        SlotWrites();
        Outputs();
        Machines();
        Transitions();
        Taps();
        Sensors();
        Goals();
        if (_r.Chance(30))
            _b.d.manipHeldSlot = WriterSlot(ValueType::Bool);
        return _b.d;
    }

private:
    Random _r;
    DescBuilder _b;
    std::vector<uint8_t> _written; // per slot: something writes it

    /// A slot of \p type; rarely any slot, or one past the table.
    uint32_t
    AnySlot(ValueType type)
    {
        std::vector<uint32_t> fit;
        for (uint32_t i = 0; i < _b.d.slots.size(); ++i)
            if (_b.d.slots[i].type == type)
                fit.push_back(i);
        if (fit.empty() || _r.Chance(1))
            return _r.Below(uint32_t(_b.d.slots.size()) + (_r.Chance(20) ? 1 : 0));
        return fit[_r.Below(uint32_t(fit.size()))];
    }

    /// A slot of \p type for a writer: one nothing writes yet or one with
    /// a merge rule, most of the time.
    uint32_t
    WriterSlot(ValueType type)
    {
        std::vector<uint32_t> fit;
        for (uint32_t i = 0; i < _b.d.slots.size(); ++i)
            if (_b.d.slots[i].type == type &&
                (!_written[i] || _b.d.slots[i].merge != MergeRule::None))
                fit.push_back(i);
        const uint32_t slot = fit.empty() || _r.Chance(3)
                                  ? AnySlot(type)
                                  : fit[_r.Below(uint32_t(fit.size()))];
        if (slot < _written.size())
            _written[slot] = 1;
        return slot;
    }

    /// A ref of \p type: a constant, a slot, or an output of a node
    /// below \p nodeLimit (rarely of any node, which may close a cycle).
    DescRef
    Ref(ValueType type, uint32_t nodeLimit, bool allowNone)
    {
        if (allowNone && _r.Chance(15))
            return DescRef();
        const uint32_t pick = _r.Below(100);
        if (pick < 30)
            return DescRef::Const(_r.Of(_r.Chance(99) ? type : _r.Type()));
        if (pick < 65)
            return DescRef::Slot(AnySlot(type));
        const uint32_t limit =
            _r.Chance(3) ? uint32_t(_b.d.nodes.size())
                         : std::min(nodeLimit, uint32_t(_b.d.nodes.size()));
        std::vector<std::pair<uint32_t, uint32_t>> fit;
        for (uint32_t n = 0; n < limit; ++n) {
            const OpInfo *op = FindOp(_b.d.nodes[n].op);
            for (uint8_t k = 0; op && k < op->outputCount; ++k)
                if (op->outputTypes[k] == type)
                    fit.push_back({n, k});
        }
        if (fit.empty())
            return DescRef::Slot(AnySlot(type));
        const auto &chosen = fit[_r.Below(uint32_t(fit.size()))];
        return DescRef::Node(chosen.first, chosen.second);
    }

    void
    Slots()
    {
        // Two slots of every type first, so a ref of any type has a home
        // and writers of one type need not collide.
        const uint32_t fixed = 2 * kValueTypeCount;
        const uint32_t count = fixed + _r.Below(14);
        for (uint32_t i = 0; i < count; ++i) {
            const ValueType type =
                i < fixed ? ValueType(i % kValueTypeCount) : _r.Type();
            MergeRule merge = MergeRule::None;
            if (_r.Chance(25)) {
                if (type == ValueType::Bool)
                    merge = MergeRule::Or;
                else if (type == ValueType::Float || type == ValueType::Int)
                    merge = _r.Chance(50) ? MergeRule::Max : MergeRule::Sum;
                else if (type == ValueType::Float2 || type == ValueType::Float3)
                    merge = MergeRule::Sum;
                if (_r.Chance(3))
                    merge = MergeRule(1 + _r.Below(3));
            }
            _b.Slot("s" + std::to_string(i), type, merge);
            if (_r.Chance(30))
                _b.d.slots.back().initial = _r.Of(type);
        }
        _written.assign(count, 0);
    }

    void
    Sources()
    {
        // Now and then none at all: every channel then runs on its default.
        const uint32_t count = _r.Chance(5) ? 0 : 1 + _r.Below(3);
        for (uint32_t i = 0; i < count; ++i) {
            const SourceKind kind = SourceKind(_r.Below(5));
            const int32_t priority = int32_t(_r.Below(3));
            _b.Source("src" + std::to_string(i), kind, priority);
            _b.d.sources.back().arbitration = Arbitration(_r.Below(3));
            _b.d.sources.back().enabled = !_r.Chance(10);
        }
    }

    void
    Channels()
    {
        const uint32_t count = _r.Below(6);
        for (uint32_t i = 0; i < count; ++i) {
            const ValueType type = _r.Type();
            const bool out = _r.Chance(25);
            // An event channel may fill a bool slot.
            const ValueType slotType =
                type == ValueType::Event && _r.Chance(50) ? ValueType::Bool
                                                          : type;
            const uint32_t slot = out ? AnySlot(slotType) : WriterSlot(slotType);
            const uint32_t channel =
                _b.Channel("ch" + std::to_string(i), type, slot,
                           out ? ChannelDirection::Out : ChannelDirection::In);
            const bool floats = type == ValueType::Float ||
                                type == ValueType::Float2 ||
                                type == ValueType::Float3;
            if (floats && _r.Chance(25)) {
                _b.d.channels[channel].hasRange = true;
                _b.d.channels[channel].rangeMin = -1;
                _b.d.channels[channel].rangeMax = 1;
            }
            if (_r.Chance(20)) {
                _b.d.channels[channel].hasDefault = true;
                _b.d.channels[channel].defaultValue = _r.Of(type);
            }
        }
    }

    void
    Nodes()
    {
        const uint32_t count = _r.Below(12);
        for (uint32_t i = 0; i < count; ++i) {
            const OpInfo *op = GetOp(_r.Below(uint32_t(GetOpCount())));
            NodeDesc node;
            node.label = "n" + std::to_string(i);
            node.op = op->name;
            node.opVersion = op->version;
            _b.d.nodes.push_back(node);
        }
        for (uint32_t i = 0; i < count; ++i) {
            const OpInfo *op = FindOp(_b.d.nodes[i].op);
            const uint32_t inputs = _r.Chance(85) ? op->inputCount
                                                  : _r.Below(op->inputCount + 1u);
            for (uint32_t k = 0; k < inputs; ++k)
                _b.d.nodes[i].inputs.push_back(Ref(op->inputTypes[k], i, true));
        }
    }

    void
    SlotWrites()
    {
        const uint32_t count = _r.Below(5);
        for (uint32_t i = 0; i < count; ++i) {
            const ValueType type = _r.Type();
            const uint32_t slot = WriterSlot(type);
            const DescRef source = Ref(type, uint32_t(_b.d.nodes.size()), false);
            _b.SlotWrite(source, slot);
        }
    }

    void
    Outputs()
    {
        static const uint8_t kinds[] = {kHostKindDouble, kHostKindFloat,
                                        kHostKindBool,   kHostKindInt,
                                        kHostKindMatrix4d, kHostKindVec3d,
                                        kHostKindVec3f};
        const uint32_t nodes = uint32_t(_b.d.nodes.size());
        const uint32_t count = _r.Below(7);
        // What the first output on each rig input made of it. Outputs that
        // share an input must be of one kind, one host kind and, for
        // bindings, one value type, so most later outputs follow the first;
        // now and then one does not, and the compiler must refuse it.
        struct Use {
            bool taken = false;
            OutputKind kind = OutputKind::RigBinding;
            ValueType type = ValueType::Float;
            uint8_t hostKind = 0;
        };
        Use uses[kRigInputs];
        // An input for an output of \p kind: mostly a free one or one
        // outputs of that kind already write.
        const auto pick = [&](OutputKind kind) {
            uint32_t input = _r.Below(kRigInputs);
            if (_r.Chance(95))
                for (uint32_t k = 0; k < kRigInputs; ++k) {
                    const uint32_t candidate = (input + k) % kRigInputs;
                    if (!uses[candidate].taken || uses[candidate].kind == kind) {
                        input = candidate;
                        break;
                    }
                }
            return input;
        };
        const auto take = [&](uint32_t input, OutputKind kind, ValueType type,
                              uint8_t hostKind) {
            if (uses[input].taken)
                return;
            uses[input].taken = true;
            uses[input].kind = kind;
            uses[input].type = type;
            uses[input].hostKind = hostKind;
        };
        for (uint32_t i = 0; i < count; ++i) {
            OutputDesc o;
            o.label = "o" + std::to_string(i);
            o.kind = OutputKind(_r.Below(4));
            switch (o.kind) {
            case OutputKind::RigBinding: {
                static const ValueType types[] = {
                    ValueType::Float, ValueType::Bool, ValueType::Int,
                    ValueType::Float3, ValueType::Quatf};
                ValueType type = types[_r.Below(5)];
                o.rigInput = pick(o.kind);
                const Use &use = uses[o.rigInput];
                const bool follow = use.taken && use.kind == o.kind && _r.Chance(95);
                if (follow)
                    type = use.type;
                o.source = Ref(type, nodes, false);
                std::vector<uint8_t> fit;
                for (uint8_t kind : kinds)
                    if (CanWriteHostKind(type, kind))
                        fit.push_back(kind);
                o.hostKind = _r.Chance(99) ? fit[_r.Below(uint32_t(fit.size()))]
                                           : kinds[_r.Below(7)];
                if (follow)
                    o.hostKind = use.hostKind;
                take(o.rigInput, o.kind, type, o.hostKind);
                if (_r.Chance(30))
                    o.weight = Ref(ValueType::Float, nodes, false);
                if (_r.Chance(30))
                    o.smoothing = 0.1;
                o.holdOnExit = _r.Chance(30);
                break;
            }
            case OutputKind::LayerDrive:
                if (_r.Chance(50))
                    o.source = Ref(ValueType::Float, nodes, false);
                o.rigInput = pick(o.kind);
                o.hostKind = _r.Chance(99) ? uint8_t(_r.Below(2)) : kHostKindVec3d;
                if (uses[o.rigInput].taken && uses[o.rigInput].kind == o.kind &&
                    _r.Chance(95))
                    o.hostKind = uses[o.rigInput].hostKind;
                take(o.rigInput, o.kind, ValueType::Float, o.hostKind);
                o.value = 0.5;
                o.fadeTime = _r.Chance(50) ? 0.05 : 0;
                break;
            case OutputKind::Event: {
                o.trigger = Ref(ValueType::Bool, nodes, false);
                o.edge = EventEdge(_r.Below(3));
                o.window = _r.Chance(30) ? 0.05 : 0;
                const uint32_t payload = _r.Below(3);
                for (uint32_t k = 0; k < payload; ++k)
                    o.payloadSlots.push_back(
                        _r.Below(uint32_t(_b.d.slots.size())));
                break;
            }
            default:
                o.move = Ref(_r.Chance(50) ? ValueType::Float2 : ValueType::Float3,
                             nodes, false);
                o.mode = LocomotionMode(_r.Below(4));
                if (_r.Chance(40)) {
                    static const uint8_t roots[] = {kHostKindVec3d, kHostKindVec3f,
                                                    kHostKindMatrix4d};
                    o.rootInput = pick(o.kind);
                    o.rootHostKind = _r.Chance(97) ? roots[_r.Below(3)]
                                                   : kinds[_r.Below(7)];
                    if (uses[o.rootInput].taken &&
                        uses[o.rootInput].kind == o.kind && _r.Chance(95))
                        o.rootHostKind = uses[o.rootInput].hostKind;
                    take(o.rootInput, o.kind, ValueType::Float3, o.rootHostKind);
                }
                break;
            }
            _b.Output(o);
        }
    }

    void
    Machines()
    {
        const uint32_t outputs = uint32_t(_b.d.outputs.size());
        const uint32_t count = _r.Below(4);
        for (uint32_t m = 0; m < count; ++m) {
            // Mostly nested under a state of an earlier machine.
            uint32_t parent = kNone;
            if (m > 0 && _r.Chance(75))
                parent = _r.Below(uint32_t(_b.d.states.size()));
            const uint32_t machine = _b.Machine("m" + std::to_string(m), parent);
            _b.d.machines[machine].maxTransitionsPerTick = 1 + _r.Below(3);
            const uint32_t states = 1 + _r.Below(4);
            for (uint32_t s = 0; s < states; ++s) {
                const uint32_t state = _b.State(
                    "m" + std::to_string(m) + "s" + std::to_string(s), machine);
                _b.d.states[state].minDuration = _r.Chance(30) ? 0.05 : 0;
                _b.d.states[state].resetOnEnter = _r.Chance(50);
                if (outputs && _r.Chance(25))
                    _b.d.states[state].onEnter.push_back(_r.Below(outputs));
                if (outputs && _r.Chance(25))
                    _b.d.states[state].onUpdate.push_back(_r.Below(outputs));
                if (outputs && _r.Chance(25))
                    _b.d.states[state].onExit.push_back(_r.Below(outputs));
            }
        }
    }

    void
    Transitions()
    {
        const uint32_t nodes = uint32_t(_b.d.nodes.size());
        for (uint32_t m = 0; m < _b.d.machines.size(); ++m) {
            std::vector<uint32_t> mine;
            for (uint32_t s = 0; s < _b.d.states.size(); ++s)
                if (_b.d.states[s].machine == m)
                    mine.push_back(s);
            const uint32_t count = _r.Below(5);
            for (uint32_t t = 0; t < count; ++t) {
                const uint32_t from = mine[_r.Below(uint32_t(mine.size()))];
                const uint32_t to =
                    _r.Chance(99) ? mine[_r.Below(uint32_t(mine.size()))]
                                  : _r.Below(uint32_t(_b.d.states.size()));
                const DescRef guard = _r.Chance(80)
                                          ? Ref(ValueType::Bool, nodes, false)
                                          : DescRef();
                const double blend = _r.Chance(50) ? 0.05 : 0;
                const uint32_t transition = _b.Transition(
                    "t" + std::to_string(_b.d.transitions.size()), from, to,
                    guard, blend);
                TransitionDesc &desc = _b.d.transitions[transition];
                desc.priority = int32_t(_r.Below(3));
                desc.fromAny = _r.Chance(15);
                desc.curve = BlendCurve(_r.Below(4));
                desc.mode = BlendMode(_r.Below(2));
                desc.interruptible = _r.Chance(70);
            }
        }
    }

    void
    Taps()
    {
        const uint32_t count = _r.Below(4);
        for (uint32_t i = 0; i < count; ++i) {
            const ValueType type = _r.Type();
            const uint32_t opOutput = _r.Below(kRigOpOutputs);
            const uint32_t slot = WriterSlot(type);
            const uint32_t tap =
                _b.Tap("tap" + std::to_string(i), opOutput, type, slot);
            if (type == ValueType::Bool && _r.Chance(50))
                _b.d.taps[tap].reduce = TapReduce(_r.Below(3));
            if ((type == ValueType::Float || type == ValueType::Int) &&
                _r.Chance(50))
                _b.d.taps[tap].reduce =
                    _r.Chance(50) ? TapReduce::Min : TapReduce::Max;
            _b.d.taps[tap].confidence = _r.Chance(50) ? 1.0f : 0.5f;
        }
    }

    void
    Sensors()
    {
        const uint32_t count = _r.Below(3);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t slot = WriterSlot(_r.Type());
            const double rate = _r.Chance(50) ? 60 : 20;
            _b.Sensor("sensor" + std::to_string(i), slot, rate);
        }
    }

    void
    Goals()
    {
        if (_b.d.machines.empty())
            return;
        std::vector<uint32_t> entry;
        for (uint32_t s = 0; s < _b.d.states.size(); ++s)
            if (_b.d.states[s].machine == _b.d.entryMachine)
                entry.push_back(s);
        const uint32_t count = _r.Below(3);
        for (uint32_t i = 0; i < count; ++i) {
            const DescRef score =
                Ref(ValueType::Float, uint32_t(_b.d.nodes.size()), false);
            const uint32_t state = entry[_r.Below(uint32_t(entry.size()))];
            const double commit = _r.Chance(50) ? 0.05 : 0;
            _b.Goal("g" + std::to_string(i), score, state, commit);
        }
    }
};

/// One tick of random input to both runners. The two must agree on
/// which pushes are accepted. False when they do not.
bool
Feed(Random *r, const Program &p, Runner *a, Runner *b)
{
    bool same = true;
    for (uint32_t channel = 0; channel < p.channels.size(); ++channel)
        for (uint32_t source = 0; source < p.sources.size(); ++source) {
            const bool push = r->Chance(50);
            // Now and then a value of another type, which is refused.
            const ValueType type =
                r->Chance(97) ? p.channels[channel].type : r->Type();
            const Value value = r->Of(type);
            if (push)
                same &= a->Push(channel, source, value) ==
                        b->Push(channel, source, value);
        }
    for (uint32_t tap = 0; tap < p.taps.size(); ++tap) {
        const uint32_t feeds = r->Below(3);
        for (uint32_t k = 0; k < feeds; ++k) {
            const Value value = r->Of(p.slots[p.taps[tap].slot].type);
            same &= a->Tap(tap, value) == b->Tap(tap, value);
        }
    }
    if (r->Chance(20)) {
        static const ValueType types[] = {
            ValueType::Float, ValueType::Bool, ValueType::Int,
            ValueType::Float3, ValueType::Quatf, ValueType::Float2};
        const uint32_t input = r->Below(kRigInputs + 1);
        const bool held = r->Chance(70);
        const Value value = r->Of(types[r->Below(6)]);
        same &= a->Drag(input, value, held) == b->Drag(input, value, held);
    }
    return same;
}

/// Everything a compiled desc must survive. False, with the reason
/// printed, at the first thing that does not hold.
bool
CheckBrain(uint64_t seed, const Program &compiled)
{
    const auto fail = [seed](const char *what, const std::string &detail) {
        std::printf("seed %llu: %s%s%s\n", (unsigned long long)seed, what,
                    detail.empty() ? "" : ": ", detail.c_str());
        return false;
    };
    std::string error;
    std::vector<uint8_t> bytes;
    if (!WriteProgram(compiled, &bytes, &error))
        return fail("WriteProgram refuses a compiled program", error);
    auto loaded = std::make_shared<Program>();
    if (!ReadProgram(bytes.data(), bytes.size(), loaded.get(), &error))
        return fail("ReadProgram refuses what the compiler wrote", error);
    std::string where;
    if (!SamePrograms(compiled, *loaded, &where))
        return fail("the program read back differs in its", where);

    {
        // Quietly first, so a refusal is reported with its seed.
        std::unique_ptr<Brain> probe = Brain::Create(loaded, nullptr, &error);
        if (!probe)
            return fail("Brain::Create refuses a compiled program", error);
    }
    auto cpp = CppRunner::Create(loaded, loaded->seed);
    auto c = CRunner::Create(bytes, *loaded, loaded->seed);
    if (!cpp || !c)
        return fail("a runner could not be created", "");
    if (cpp->Snapshot() != c->Snapshot())
        return fail("the C API and the C++ runtime differ before any tick", "");

    Random input(seed ^ 0x5bd1e995u);
    Random inputAtRollback(0);
    std::vector<std::vector<uint8_t>> snapshots(kTicks + 1);
    std::vector<uint64_t> queriesAtRollback;
    std::vector<std::string> rigStates(kTicks + 1);
    size_t linesAtRollback = 0;
    // Feed drags rig inputs 0 .. kRigInputs, so at most kRigInputs + 1 of
    // them are drag-only: no snapshot may exceed the bound for that many.
    const size_t maxSnapshot = cpp->GetBrain().GetSnapshotMaxSize(kRigInputs + 1);
    if (brain_snapshot_max_size(c->GetBrain(), kRigInputs + 1) != maxSnapshot)
        return fail("brain_snapshot_max_size differs from GetSnapshotMaxSize", "");
    size_t largestSnapshot = 0;
    for (uint64_t tick = 1; tick <= kTicks; ++tick) {
        if (!Feed(&input, *loaded, cpp.get(), c.get()))
            return fail("the C API accepts an input the C++ runtime refuses, "
                        "or the reverse, before tick", std::to_string(tick));
        // Pushes and drags pending: the variable parts are at their
        // largest between a feed and its tick.
        largestSnapshot = std::max(largestSnapshot, cpp->Snapshot().size());
        cpp->Tick();
        c->Tick();
        snapshots[tick] = cpp->Snapshot();
        largestSnapshot = std::max(largestSnapshot, snapshots[tick].size());
        if (largestSnapshot > maxSnapshot)
            return fail("a snapshot is larger than GetSnapshotMaxSize on tick",
                        std::to_string(tick));
        if (snapshots[tick] != c->Snapshot())
            return fail("snapshots differ between the C API and the C++ "
                        "runtime on tick", std::to_string(tick));
        if (cpp->LastTickLines() != c->LastTickLines())
            return fail("host calls differ between the C API and the C++ "
                        "runtime on tick", std::to_string(tick));
        rigStates[tick] = c->log.RigState();
        if (cpp->log.RigState() != rigStates[tick])
            return fail("the rig's inputs differ between the C API and the "
                        "C++ runtime on tick", std::to_string(tick));
        // A snapshot restores to itself.
        if (!cpp->Restore(snapshots[tick]) || cpp->Snapshot() != snapshots[tick])
            return fail("a snapshot does not restore to itself on tick",
                        std::to_string(tick));
        if (tick == kRollbackTick) {
            inputAtRollback = input;
            queriesAtRollback = c->log.sensorQueries;
            linesAtRollback = c->log.lines.size();
        }
    }

    // Rollback through the C API, the host's own state going back too.
    const std::vector<std::string> tail(c->log.lines.begin() + long(linesAtRollback),
                                        c->log.lines.end());
    if (!c->Restore(snapshots[kRollbackTick]) ||
        !cpp->Restore(snapshots[kRollbackTick]))
        return fail("the rollback snapshot is refused", "");
    c->log.sensorQueries = queriesAtRollback;
    cpp->log.sensorQueries = queriesAtRollback;
    // The rig is not rolled back: it holds what tick kTicks left, and the
    // restore queued the inputs the abandoned ticks set and tick
    // kRollbackTick had not.
    std::vector<uint32_t> pending(
        brain_pending_rig_resets(c->GetBrain(), nullptr, 0));
    if (brain_pending_rig_resets(c->GetBrain(), pending.data(),
                                 uint32_t(pending.size())) != pending.size() ||
        pending != cpp->GetBrain().GetPendingRigResets())
        return fail("the pending rig resets differ between the C API and the "
                    "C++ runtime", "");
    c->log.lines.clear();
    Random replay = inputAtRollback;
    for (uint64_t tick = kRollbackTick + 1; tick <= kTicks; ++tick) {
        Feed(&replay, *loaded, cpp.get(), c.get());
        cpp->Tick();
        c->Tick();
        if (c->Snapshot() != snapshots[tick] || cpp->Snapshot() != snapshots[tick])
            return fail("the rollback diverges on tick", std::to_string(tick));
        if (c->log.RigState() != rigStates[tick] ||
            cpp->log.RigState() != rigStates[tick])
            return fail("the rig's inputs after the rollback differ from the "
                        "straight run's on tick", std::to_string(tick));
    }
    // The calls are the straight run's, except that the first tick also
    // resets each queued input, which may add a commit.
    const std::string second = "tick " + std::to_string(kRollbackTick + 2);
    auto firstTick = [&](std::vector<std::string> lines) {
        const auto end = std::find(lines.begin(), lines.end(), second);
        std::vector<std::string> kept;
        for (auto it = lines.begin(); it != end; ++it) {
            bool undo = *it == "commit";
            for (uint32_t input : pending)
                undo |= *it == "reset " + std::to_string(input);
            if (!undo)
                kept.push_back(*it);
        }
        kept.insert(kept.end(), end, lines.end());
        return kept;
    };
    if (firstTick(c->log.lines) != firstTick(tail))
        return fail("host calls differ after the rollback", "");
    // Each queued input is reset on that tick, unless the tick sets it.
    const auto firstEnd = std::find(c->log.lines.begin(), c->log.lines.end(), second);
    for (uint32_t input : pending) {
        const std::string reset = "reset " + std::to_string(input);
        const std::string set = "set " + std::to_string(input) + " ";
        size_t touched = 0;
        for (auto it = c->log.lines.begin(); it != firstEnd; ++it)
            touched += *it == reset || it->compare(0, set.size(), set) == 0;
        if (touched != 1)
            return fail("a queued rig input was not reset or set exactly once "
                        "on the first tick after the rollback: input",
                        std::to_string(input));
    }
    return true;
}

} // namespace

int
main(int argc, char **argv)
{
    // An optional count of descs, and an optional single seed to rerun.
    const uint64_t count = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3000;
    const uint64_t only = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 0;

    uint64_t compiled = 0, refused = 0, failed = 0;
    std::map<std::string, uint64_t> codes;
    for (uint64_t seed = 1; seed <= count; ++seed) {
        if (only && seed != only)
            continue;
        Generator generator(seed * 0x9e3779b97f4a7c15ull);
        const BrainDesc desc = generator.Make();
        Program program;
        program.seed = 0x5e17a11e;
        std::vector<Diagnostic> diagnostics;
        if (!Compile(desc, &program, &diagnostics)) {
            ++refused;
            // A refusal names its reason and leaves the program alone.
            bool hasError = false;
            for (const Diagnostic &g : diagnostics)
                if (g.severity == Diagnostic::Severity::Error) {
                    if (!hasError)
                        ++codes[g.code];
                    hasError = true;
                    CHECK(!g.message.empty());
                    // "internal" says the compiler emitted a program its
                    // own validator refuses.
                    CHECK_MSG(g.code != "internal", "seed %llu: %s",
                              (unsigned long long)seed, g.message.c_str());
                }
            CHECK(hasError);
            CHECK(program.seed == 0x5e17a11e && program.slots.empty());
            continue;
        }
        ++compiled;
        if (!CheckBrain(seed, program)) {
            ++failed;
            ++Failures();
            if (failed >= 10) {
                std::printf("stopping after 10 failing seeds\n");
                break;
            }
        }
    }

    std::printf("%llu descs: %llu compiled and ran, %llu refused (",
                (unsigned long long)(compiled + refused),
                (unsigned long long)compiled, (unsigned long long)refused);
    bool first = true;
    for (const auto &code : codes) {
        std::printf("%s%s %llu", first ? "" : ", ", code.first.c_str(),
                    (unsigned long long)code.second);
        first = false;
    }
    std::printf(")\n");
    // The generator must keep producing brains that compile, or this
    // test checks nothing.
    if (!only)
        CHECK(compiled * 4 >= count);
    return Finish("brainE2ERandom");
}
