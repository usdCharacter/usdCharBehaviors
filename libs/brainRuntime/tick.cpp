#include "brainRuntime/impl.h"

namespace brain {

using namespace detail;

namespace {

void
Record(std::vector<InputEvent> &events, InputEvent::Kind kind, uint64_t tick,
       uint32_t index, uint32_t source, float confidence, const Value &value)
{
    InputEvent e;
    e.kind = kind;
    e.tick = tick;
    e.index = index;
    e.source = source;
    e.confidence = confidence;
    e.value = value;
    events.push_back(e);
}

// Componentwise max; logical or for Bool and Event.
void
MaxInto(Value &acc, const Value &v)
{
    const int n = ValueTypeFloatCount(acc.type);
    if (n) {
        for (int k = 0; k < n; ++k)
            if (v.f[k] > acc.f[k])
                acc.f[k] = v.f[k];
    } else if (acc.type == ValueType::Int) {
        if (v.i > acc.i)
            acc.i = v.i;
    } else {
        acc.i = acc.i || v.i;
    }
}

void
Merge(MergeRule rule, Value &acc, const Value &v)
{
    const int n = ValueTypeFloatCount(acc.type);
    switch (rule) {
    case MergeRule::Max:
        MaxInto(acc, v);
        break;
    case MergeRule::Or:
        acc = BoolLike(acc.type, acc.AsBool() || v.AsBool());
        break;
    case MergeRule::Sum:
        if (n) {
            for (int k = 0; k < n; ++k)
                acc.f[k] = acc.f[k] + v.f[k];
        } else if (acc.type == ValueType::Int) {
            acc.i = int32_t(uint32_t(acc.i) + uint32_t(v.i)); // wraps
        } else {
            acc.i = acc.i || v.i;
        }
        break;
    default:
        acc = v; // one writer is the compiler's promise; the last one lands
        break;
    }
}

} // namespace

/// One writer's value for \p slot. The first writer of a tick assigns
/// the value and its meta; a later writer of the same tick combines by
/// the slot's merge rule, keeps the smaller confidence, and leaves the
/// source only when both writers name the same one. A NaN is stored as
/// the canonical one.
void
Brain::Impl::WriteSlot(uint32_t slot, const Value &value, float confidence,
                       uint32_t source)
{
    SlotMeta &meta = state.meta[slot];
    if (meta.tick != state.tick) {
        state.slots[slot] = value;
        CanonNaNs(state.slots[slot]);
        meta.tick = state.tick;
        meta.confidence = confidence;
        meta.source = source;
        return;
    }
    Merge(program->slots[slot].merge, state.slots[slot], value);
    CanonNaNs(state.slots[slot]);
    if (confidence < meta.confidence)
        meta.confidence = confidence;
    if (meta.source != source)
        meta.source = kNone;
}

void
Brain::Impl::Tick()
{
    ++state.tick;
    state.fired.clear();
    for (uint8_t &pulse : exitPulse)
        pulse = 0;
    rigTouched = false;

    SampleInputs();
    ReadTapsAndSensors();
    RunOps();
    StepGoals();
    StepMachines();
    CommitSlots();
    WriteRig();
}

/// Step 1. A channel slot is written on every tick, by the arbitration
/// winner or by the default, so its meta tick is always the current tick
/// and the channel is the slot's first writer of the tick even when
/// nobody pushed. Drag pushes are sampled here too, so the held flag of
/// step 5 and the overrides of step 6 see the same sample.
void
Brain::Impl::SampleInputs()
{
    const Program &p = *program;
    State &st = state;
    const size_t sourceCount = p.sources.size();

    for (size_t s = 0; s < sourceCount; ++s) {
        const UpstreamLink &link = upstream[s];
        if (!link.mind || !st.sourceEnabled[s])
            continue;
        const Impl &mind = *link.mind->_impl;
        for (const auto &pair : link.channels) {
            const ChannelDef &in = p.channels[pair.first];
            Value v = mind.state.slots[mind.program->channels[pair.second].slot];
            if (in.type == ValueType::Event)
                v = Value::Event(v.AsBool()); // the mind's slot may be bool
            const size_t at = size_t(pair.first) * sourceCount + s;
            st.pushSet[at] = 1;
            st.pushValue[at] = v;
        }
    }

    for (size_t c = 0; c < p.channels.size(); ++c) {
        const ChannelDef &ch = p.channels[c];
        if (ch.direction != ChannelDirection::In)
            continue;
        // With no sources both tables are empty and the offset is 0.
        uint8_t *set = st.pushSet.data() + c * sourceCount;
        Value *pushed = st.pushValue.data() + c * sourceCount;
        uint32_t top = kNone;
        for (size_t s = 0; s < sourceCount; ++s) {
            if (!set[s])
                continue;
            if (top == kNone || p.sources[s].priority > p.sources[top].priority)
                top = uint32_t(s);
            if (recording)
                Record(events, InputEvent::Kind::Input, st.tick, uint32_t(c),
                       uint32_t(s), 1, pushed[s]);
        }
        const int floats = ValueTypeFloatCount(ch.type);
        Value v = ch.defaultValue;
        if (top != kNone) {
            v = pushed[top];
            const Arbitration rule = p.sources[top].arbitration;
            if (rule == Arbitration::Max && ch.type != ValueType::Quatf) {
                // Every pushing source takes part, whatever its priority.
                for (size_t s = 0; s < sourceCount; ++s)
                    if (set[s])
                        MaxInto(v, pushed[s]);
            } else if (rule == Arbitration::Blend && floats) {
                // Equal weights over the sources sharing the top priority.
                Blend blend;
                for (size_t s = 0; s < sourceCount; ++s)
                    if (set[s] && p.sources[s].priority == p.sources[top].priority)
                        blend.Add(pushed[s], 1.0f);
                blend.Result(&v);
            }
        }
        if (ch.hasRange && floats && ch.type != ValueType::Quatf) {
            for (int k = 0; k < floats; ++k) {
                if (v.f[k] < ch.rangeMin)
                    v.f[k] = ch.rangeMin;
                if (v.f[k] > ch.rangeMax)
                    v.f[k] = ch.rangeMax;
            }
        }
        if (p.slots[ch.slot].type == ValueType::Bool && ch.type == ValueType::Event)
            v = Value::Bool(v.i != 0);
        WriteSlot(ch.slot, v, 1, top);
        for (size_t s = 0; s < sourceCount; ++s) {
            set[s] = 0;
            pushed[s] = Value();
        }
    }

    auto sample = [this](TargetState &t) {
        if (t.hostHeldPending) {
            if (recording)
                Record(events, InputEvent::Kind::Held, state.tick, t.rigInput,
                       t.hostHeldNext, 1, Value());
            t.hostHeld = t.hostHeldNext;
            t.hostHeldPending = false;
            t.hostHeldNext = false;
        }
        if (!t.pending)
            return;
        if (recording)
            Record(events, InputEvent::Kind::Drag, state.tick, t.rigInput,
                   t.pendingHeld, 1, t.pendingValue);
        if (t.pendingHeld) {
            t.dragMode = kDragHeld;
            t.dragValue = t.pendingValue;
            t.releaseK = 0;
        } else if (t.dragMode == kDragHeld) {
            // Step 6 reports the release with the last value held.
            t.released = true;
            t.releasedValue = t.dragValue;
            // With no blend the override ends here and the brain's own
            // value is written this tick.
            t.dragMode = program->manipReleaseBlendTicks ? kDragReleasing : kDragNone;
            t.releaseK = 0;
            if (t.dragMode == kDragNone)
                t.dragValue = Value();
        }
        t.pending = false;
        t.pendingHeld = false;
        t.pendingValue = Value();
    };
    for (TargetState &t : st.targets)
        sample(t);
    for (TargetState &t : st.extraTargets)
        sample(t);
}

/// Step 2, taps in tap order, then sensors in sensor order. A tap nobody
/// fed keeps its slot and meta, so its age grows.
void
Brain::Impl::ReadTapsAndSensors()
{
    const Program &p = *program;
    State &st = state;
    for (size_t t = 0; t < p.taps.size(); ++t) {
        TapState &ts = st.taps[t];
        if (!ts.fed)
            continue;
        const TapDef &td = p.taps[t];
        WriteSlot(td.slot, ts.acc, td.confidence, kNone);
        ts = TapState();
    }
    for (size_t s = 0; s < p.sensors.size(); ++s) {
        SensorState &ss = st.sensors[s];
        if (!ss.hasAnswer)
            continue;
        WriteSlot(p.sensors[s].resultSlot, ss.answer, ss.confidence, kNone);
        ss.hasAnswer = false;
        ss.answer = Value();
        ss.confidence = 1;
    }
}

/// Step 3. Cycle-breaking ops publish from their state first, so an op
/// earlier in the list can read a delay that is stored later in the list.
void
Brain::Impl::RunOps()
{
    const Program &p = *program;
    State &st = state;
    OpContext ctx;
    ctx.dt = dt;
    ctx.seed = seed;
    ctx.tick = st.tick;
    Value in[kOpMaxInputs];
    Value out[kOpMaxOutputs];
    uint64_t age[kOpMaxInputs];
    float confidence[kOpMaxInputs];
    ctx.inputAge = age;
    ctx.inputConfidence = confidence;

    for (int k = 0; k < kOpMaxInputs; ++k) {
        age[k] = 0;
        confidence[k] = 1;
    }
    for (uint32_t i : breakOps) {
        const OpDef &op = p.ops[i];
        const OpInfo &info = *opInfos[i];
        ctx.node = i;
        ctx.state = info.stateWords ? &st.opState[op.firstState] : nullptr;
        for (uint8_t k = 0; k < info.inputCount; ++k)
            in[k] = info.inputDefaults[k]; // emit reads state only
        info.emit(ctx, in, out);
        for (uint8_t k = 0; k < info.outputCount; ++k) {
            CanonNaNs(out[k]);
            wires[op.firstWire + k] = out[k];
        }
    }

    for (size_t i = 0; i < p.ops.size(); ++i) {
        const OpDef &op = p.ops[i];
        const OpInfo &info = *opInfos[i];
        ctx.node = uint32_t(i);
        ctx.state = info.stateWords ? &st.opState[op.firstState] : nullptr;
        for (uint8_t k = 0; k < info.inputCount; ++k) {
            age[k] = 0;
            confidence[k] = 1;
            if (k >= op.inputs.size() || op.inputs[k].kind == RefKind::None) {
                in[k] = info.inputDefaults[k];
                continue;
            }
            const Ref &r = op.inputs[k];
            in[k] = Resolve(r);
            if (r.kind == RefKind::Slot) {
                // A slot never written has meta tick 0 and is infinitely old.
                const uint64_t written = st.meta[r.index].tick;
                age[k] = written ? st.tick - written : UINT64_MAX;
                confidence[k] = st.meta[r.index].confidence;
            }
        }
        if (info.breaksCycle) {
            // Its wires were published above; the kernel only stores state.
            Value unused[kOpMaxOutputs];
            info.kernel(ctx, in, unused);
            continue;
        }
        // A NaN a kernel made has the CPU's bits; the wire gets the
        // canonical one.
        info.kernel(ctx, in, out);
        for (uint8_t k = 0; k < info.outputCount; ++k) {
            CanonNaNs(out[k]);
            wires[op.firstWire + k] = out[k];
        }
    }

    for (size_t w = 0; w < p.slotWrites.size(); ++w)
        pendingWrites[w] = Resolve(p.slotWrites[w].source);
}

/// Step 4, goals. The best goal is the highest score * weight above zero
/// (ties: lowest index). The current goal is kept while no goal scores,
/// and for commitTicks ticks after it was picked: picked on tick T, it
/// can be replaced on tick T + commitTicks at the earliest.
void
Brain::Impl::StepGoals()
{
    const Program &p = *program;
    State &st = state;
    if (p.goals.empty())
        return;
    uint32_t best = kNone;
    float bestScore = 0;
    for (size_t g = 0; g < p.goals.size(); ++g) {
        const float score = Resolve(p.goals[g].score).f[0] * p.goals[g].weight;
        if (score > bestScore) {
            bestScore = score;
            best = uint32_t(g);
        }
    }
    if (st.currentGoal != kNone && st.ticksSinceSwitch != 0xffffffffu)
        ++st.ticksSinceSwitch;
    if (best == kNone || best == st.currentGoal)
        return;
    if (st.currentGoal != kNone &&
        st.ticksSinceSwitch < p.goals[st.currentGoal].commitTicks)
        return;
    st.currentGoal = best;
    st.ticksSinceSwitch = 0;
    ForceState(p.goals[best].enterState);
}

/// A goal switch: the state's machine goes there with no blend, through
/// the same exit and enter path as a transition, but it is not a
/// transition and GetFiredTransitions does not list it. A machine whose
/// parent state is not active only remembers the state for its resume.
void
Brain::Impl::ForceState(uint32_t s)
{
    const uint32_t m = program->states[s].machine;
    MachineState &ms = state.machines[m];
    if (ms.active == kNone) {
        ms.last = s;
        ms.ticksInState = 0;
        return;
    }
    if (ms.active == s)
        return;
    ExitState(ms.active);
    Activate(m, s, false);
}

/// Exits \p s and, below it, the active state of each nested machine in
/// turn, which goes inactive keeping its `last` and tick count for a
/// resume. A loop, not a recursion; the chain is at most kMaxMachineDepth
/// long in a valid program and the count stops it in any other.
void
Brain::Impl::ExitState(uint32_t s)
{
    for (size_t step = 0; step <= state.machines.size(); ++step) {
        const StateDef &sd = program->states[s];
        for (uint32_t o : sd.onExit)
            exitPulse[o] = 1;
        if (sd.childMachine == kNone)
            return;
        MachineState &ms = state.machines[sd.childMachine];
        if (ms.active == kNone)
            return;
        s = ms.active;
        ms.active = kNone;
        ms.blend = BlendState();
    }
}

/// Enters \p s. Its child machine restarts at its initial state when the
/// state says resetOnEnter or the child never ran; otherwise it resumes
/// its last state with that state's tick count, and so do the machines
/// below it (deep history). A loop bounded like ExitState's.
void
Brain::Impl::Activate(uint32_t m, uint32_t s, bool resumed)
{
    for (size_t step = 0; step <= state.machines.size(); ++step) {
        MachineState &ms = state.machines[m];
        ms.active = s;
        ms.last = s;
        ms.blend = BlendState();
        if (!resumed)
            ms.ticksInState = 0;
        const StateDef &sd = program->states[s];
        if (sd.childMachine == kNone)
            return;
        const MachineState &child = state.machines[sd.childMachine];
        resumed = child.last != kNone && (resumed || !sd.resetOnEnter);
        m = sd.childMachine;
        s = resumed ? child.last : program->machines[m].initialState;
    }
}

void
Brain::Impl::TakeTransition(uint32_t m, uint32_t t)
{
    const TransitionDef &td = program->transitions[t];
    MachineState &ms = state.machines[m];
    const uint32_t from = ms.active;
    ExitState(from);
    Activate(m, td.to, false);
    // Inertialize switches at once: the outputs of the state entered are
    // at full weight on this tick, the transition's inertializers are
    // pulsed so that the rig's RigExecInertialize ops hide the jump over
    // blendTicks, and `interruptible` has nothing to guard.
    if (td.mode == BlendMode::Inertialize)
        RaiseInertializers(td);
    if (td.mode == BlendMode::Crossfade && td.blendTicks > 0) {
        ms.blend.active = true;
        ms.blend.from = from;
        ms.blend.elapsed = 0;
        ms.blend.ticks = td.blendTicks;
        ms.blend.curve = uint8_t(td.curve);
        ms.blend.interruptible = td.interruptible;
    }
    state.fired.push_back(t);
}

/// Step 4, machines. Tick counting: a state entered on tick E is checked
/// with ticksInState = k on tick E + k, so it can be left on tick
/// E + minTicks at the earliest (minTicks 0: on the tick it was entered,
/// as part of a chain). Initial states count as entered on tick 1.
/// Blends: a transition taken on tick T with blendTicks N has progress
/// k / N on tick T + k; IsBlending is true through tick T + N - 1, and a
/// non-interruptible blend allows the next transition on tick T + N. A
/// transition taken during a blend replaces it: there is one cross-fade
/// per machine. A machine takes at most maxTransitionsPerTick transitions
/// (itself at most kMaxTransitionsPerTick), so `fired` stays inside what
/// Create reserved.
void
Brain::Impl::StepMachines()
{
    const Program &p = *program;
    State &st = state;
    for (uint32_t m : machineOrder) {
        MachineState &ms = st.machines[m];
        if (ms.active == kNone)
            continue;
        if (ms.blend.active && ++ms.blend.elapsed >= ms.blend.ticks)
            ms.blend = BlendState();
        const uint32_t limit = p.machines[m].maxTransitionsPerTick;
        for (uint32_t taken = 0; taken < limit; ++taken) {
            const StateDef &sd = p.states[ms.active];
            if (ms.ticksInState < sd.minTicks)
                break;
            if (ms.blend.active && !ms.blend.interruptible)
                break;
            uint32_t take = kNone;
            for (uint32_t t : sd.transitions) {
                const Ref &guard = p.transitions[t].guard;
                if (guard.kind == RefKind::None || Resolve(guard).i != 0) {
                    take = t;
                    break;
                }
            }
            if (take == kNone)
                break;
            TakeTransition(m, take);
        }
        if (ms.ticksInState != 0xffffffffu)
            ++ms.ticksInState;
    }
}

/// Step 5. Slot writes land in table order, each through WriteSlot, so
/// they merge with one another and with what steps 1 and 2 wrote on this
/// tick; the manip held flag is the tick's last writer.
void
Brain::Impl::CommitSlots()
{
    const Program &p = *program;
    State &st = state;
    for (size_t w = 0; w < p.slotWrites.size(); ++w)
        WriteSlot(p.slotWrites[w].slot, pendingWrites[w], 1, kNone);

    if (p.manipHeldSlot != kNone) {
        bool held = false;
        for (const TargetState &t : st.targets)
            held |= t.dragMode == kDragHeld || t.hostHeld;
        for (const TargetState &t : st.extraTargets)
            held |= t.dragMode == kDragHeld || t.hostHeld;
        WriteSlot(p.manipHeldSlot, Value::Bool(held), 1, kNone);
    }
}

} // namespace brain
