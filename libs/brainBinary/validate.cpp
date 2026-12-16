#include "brainBinary/binary.h"

#include <cmath>
#include <sstream>

namespace brain {
namespace {

struct Checker {
    const Program &p;
    std::string *error;
    bool ok = true;

    bool Fail(const std::string &what)
    {
        if (ok && error)
            *error = what;
        ok = false;
        return false;
    }
    bool Index(uint32_t index, size_t count, const char *what,
               const std::string &owner, bool optional = false)
    {
        if (optional && index == kNone)
            return true;
        if (index < count)
            return true;
        std::ostringstream s;
        s << what << " index " << index << " of '" << owner
          << "' is outside its table of " << count;
        return Fail(s.str());
    }
    bool ValueOk(const Value &v, const char *what, const std::string &owner)
    {
        if (uint8_t(v.type) >= kValueTypeCount)
            return Fail(std::string(what) + " of '" + owner +
                        "' has an unknown value type");
        return true;
    }
    // Type of a ref, when the tables give it.
    bool RefType(const Ref &r, ValueType *type, const char *what,
                 const std::string &owner)
    {
        switch (r.kind) {
        case RefKind::None:
            return false;
        case RefKind::Const:
            if (!ValueOk(r.constant, what, owner))
                return false;
            *type = r.constant.type;
            return true;
        case RefKind::Slot:
            if (!Index(r.index, p.slots.size(), what, owner))
                return false;
            *type = p.slots[r.index].type;
            return true;
        case RefKind::Wire:
            if (!Index(r.index, p.wires.size(), what, owner))
                return false;
            *type = p.wires[r.index];
            return true;
        }
        Fail(std::string(what) + " of '" + owner + "' has an unknown ref kind");
        return false;
    }
    void RefIs(const Ref &r, ValueType want, const char *what,
               const std::string &owner, bool optional)
    {
        if (r.kind == RefKind::None) {
            if (!optional)
                Fail(std::string(what) + " of '" + owner + "' is not set");
            return;
        }
        ValueType t;
        if (RefType(r, &t, what, owner) && t != want)
            Fail(std::string(what) + " of '" + owner + "' is " +
                 ValueTypeName(t) + ", expected " + ValueTypeName(want));
    }
    void RefAny(const Ref &r, const char *what, const std::string &owner)
    {
        ValueType t;
        if (r.kind != RefKind::None)
            RefType(r, &t, what, owner);
    }
};

} // namespace

bool
ValidateProgram(const Program &p, std::string *error)
{
    Checker c{p, error};
    if (p.formatVersion != kBrainFormatVersion)
        return c.Fail("program format version " +
                      std::to_string(p.formatVersion) + " is not " +
                      std::to_string(kBrainFormatVersion));
    if (!std::isfinite(p.tickRate) || p.tickRate <= 0 || p.tickRate > 1000)
        return c.Fail("tick rate must be in (0, 1000] Hz");
    c.Index(p.entryMachine, p.machines.size(), "entry machine", "program", true);
    if (p.manipHeldSlot != kNone) {
        if (c.Index(p.manipHeldSlot, p.slots.size(), "manip held slot", "program") &&
            p.slots[p.manipHeldSlot].type != ValueType::Bool)
            c.Fail("manip held slot must be bool");
    }
    for (const SlotDef &s : p.slots) {
        if (uint8_t(s.type) >= kValueTypeCount)
            c.Fail("slot '" + s.label + "' has an unknown type");
        else if (s.initial.type != s.type)
            c.Fail("slot '" + s.label + "' initial value is not of its type");
    }
    for (const ChannelDef &ch : p.channels) {
        if (c.Index(ch.slot, p.slots.size(), "slot", ch.label)) {
            const ValueType st = p.slots[ch.slot].type;
            // An event channel fills a bool or event slot.
            const bool match = st == ch.type ||
                (ch.type == ValueType::Event && st == ValueType::Bool);
            if (!match)
                c.Fail("channel '" + ch.label + "' is " + ValueTypeName(ch.type) +
                       " but its slot is " + ValueTypeName(st));
        }
        if (ch.defaultValue.type != ch.type)
            c.Fail("channel '" + ch.label + "' default is not of its type");
    }
    for (ValueType w : p.wires)
        if (uint8_t(w) >= kValueTypeCount)
            c.Fail("a wire has an unknown type");
    for (const OpDef &op : p.ops) {
        c.Index(op.opName, p.opNames.size(), "op name", op.label);
        if (op.firstWire > p.wires.size())
            c.Fail("op '" + op.label + "' wires are outside the wire table");
        if (op.firstState > p.opStateWords)
            c.Fail("op '" + op.label + "' state is outside the state words");
        for (const Ref &r : op.inputs)
            c.RefAny(r, "input", op.label);
    }
    for (const SlotWriteDef &w : p.slotWrites) {
        if (!c.Index(w.slot, p.slots.size(), "slot", "slot write"))
            continue;
        c.RefIs(w.source, p.slots[w.slot].type, "source",
                "write to slot '" + p.slots[w.slot].label + "'", false);
    }
    for (size_t m = 0; m < p.machines.size(); ++m) {
        const MachineDef &mc = p.machines[m];
        c.Index(mc.parentState, p.states.size(), "parent state", mc.label, true);
        if (mc.parentState != kNone && mc.parentState < p.states.size() &&
            p.states[mc.parentState].childMachine != m)
            c.Fail("machine '" + mc.label + "' and its parent state disagree");
        bool initialIsChild = false;
        for (uint32_t s : mc.states) {
            if (!c.Index(s, p.states.size(), "state", mc.label))
                continue;
            if (p.states[s].machine != m)
                c.Fail("state '" + p.states[s].label + "' is listed by machine '" +
                       mc.label + "' but names another");
            initialIsChild |= s == mc.initialState;
        }
        if (!initialIsChild)
            c.Fail("machine '" + mc.label + "' initial state is not its child");
        if (mc.maxTransitionsPerTick == 0)
            c.Fail("machine '" + mc.label + "' allows no transitions");
    }
    for (size_t s = 0; s < p.states.size(); ++s) {
        const StateDef &st = p.states[s];
        if (!c.Index(st.machine, p.machines.size(), "machine", st.label))
            continue;
        c.Index(st.childMachine, p.machines.size(), "child machine", st.label, true);
        if (st.childMachine != kNone && st.childMachine < p.machines.size() &&
            p.machines[st.childMachine].parentState != s)
            c.Fail("state '" + st.label + "' and its child machine disagree");
        for (const auto *list : {&st.onEnter, &st.onUpdate, &st.onExit})
            for (uint32_t o : *list)
                if (c.Index(o, p.outputs.size(), "output", st.label) &&
                    p.outputs[o].always)
                    c.Fail("output '" + p.outputs[o].label +
                           "' is named by state '" + st.label +
                           "' but marked always");
        for (uint32_t t : st.transitions) {
            if (!c.Index(t, p.transitions.size(), "transition", st.label))
                continue;
            const uint32_t to = p.transitions[t].to;
            if (to < p.states.size() && p.states[to].machine != st.machine)
                c.Fail("transition '" + p.transitions[t].label +
                       "' leaves its state machine");
        }
    }
    for (const TransitionDef &t : p.transitions) {
        c.Index(t.to, p.states.size(), "target state", t.label);
        c.RefIs(t.guard, ValueType::Bool, "guard", t.label, true);
    }
    for (const OutputDef &o : p.outputs) {
        switch (o.kind) {
        case OutputKind::RigBinding:
            if (o.source.kind == RefKind::None)
                c.Fail("rig binding '" + o.label + "' has no source");
            c.RefAny(o.source, "source", o.label);
            c.RefIs(o.weight, ValueType::Float, "weight", o.label, true);
            if (o.rigInput == kNone)
                c.Fail("rig binding '" + o.label + "' has no target");
            break;
        case OutputKind::LayerDrive:
            c.RefIs(o.source, ValueType::Float, "source", o.label, true);
            if (o.rigInput == kNone)
                c.Fail("layer drive '" + o.label + "' has no layer");
            break;
        case OutputKind::Event:
            c.RefIs(o.trigger, ValueType::Bool, "trigger", o.label, false);
            for (uint32_t s : o.payloadSlots)
                c.Index(s, p.slots.size(), "payload slot", o.label);
            break;
        case OutputKind::Locomotion: {
            ValueType t;
            if (o.move.kind == RefKind::None)
                c.Fail("locomotion '" + o.label + "' has no move source");
            else if (c.RefType(o.move, &t, "move", o.label) &&
                     t != ValueType::Float2 && t != ValueType::Float3)
                c.Fail("locomotion '" + o.label + "' move must be float2 or float3");
            break;
        }
        default:
            c.Fail("output '" + o.label + "' has an unknown kind");
        }
    }
    for (const TapDef &t : p.taps) {
        c.Index(t.slot, p.slots.size(), "slot", t.label);
        if (t.rigOpOutput == kNone)
            c.Fail("tap '" + t.label + "' names no rig op output");
    }
    for (const SensorDef &s : p.sensors) {
        c.Index(s.resultSlot, p.slots.size(), "result slot", s.label);
        if (s.periodTicks == 0)
            c.Fail("sensor '" + s.label + "' has a zero period");
    }
    for (const GoalDef &g : p.goals) {
        c.RefIs(g.score, ValueType::Float, "score", g.label, false);
        c.Index(g.enterState, p.states.size(), "enter state", g.label);
    }
    return c.ok;
}

uint64_t
HashRigTable(const RigTable &table)
{
    uint64_t h = 0xcbf29ce484222325ull;
    auto byte = [&h](uint8_t b) { h = (h ^ b) * 0x100000001b3ull; };
    auto u64 = [&byte](uint64_t v) { for (int i = 0; i < 8; ++i) byte(uint8_t(v >> (8 * i))); };
    auto text = [&byte](const std::string &s) { for (char ch : s) byte(uint8_t(ch)); byte(0); };
    u64(table.inputs.size());
    for (const RigTable::Input &in : table.inputs) {
        text(in.name);
        byte(in.hostKind);
    }
    u64(table.opOutputs.size());
    for (const std::string &o : table.opOutputs)
        text(o);
    return h ? h : 1;
}

bool
CheckRigPin(const Program &program, const RigTable *table,
            uint32_t rigexecFormatVersion, uint32_t registryAbiVersion,
            std::string *error)
{
    auto fail = [error](const std::string &what) {
        if (error)
            *error = what + "; recompile the brain against this rig (brainc)";
        return false;
    };
    const RigPin &pin = program.rig;
    if (!table) {
        if (pin.tableHash != 0)
            return fail("the brain was compiled against a rig but none is bound");
        return true;
    }
    if (pin.rigexecFormatVersion != rigexecFormatVersion)
        return fail("the brain was compiled for .rigexec format " +
                    std::to_string(pin.rigexecFormatVersion) + ", this rig is " +
                    std::to_string(rigexecFormatVersion));
    if (pin.registryAbiVersion != registryAbiVersion)
        return fail("the brain was compiled for op registry ABI " +
                    std::to_string(pin.registryAbiVersion) + ", this host has " +
                    std::to_string(registryAbiVersion));
    if (pin.tableHash != HashRigTable(*table))
        return fail("the rig's input and op output tables differ from the ones "
                    "the brain was compiled against");
    return true;
}

} // namespace brain
