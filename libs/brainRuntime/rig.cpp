#include "brainRuntime/impl.h"

#include <algorithm>

namespace brain {

using namespace detail;

namespace {

float
Curve(uint8_t curve, float t)
{
    switch (BlendCurve(curve)) {
    case BlendCurve::Smoothstep: return t * t * (3.0f - 2.0f * t);
    case BlendCurve::EaseIn: return t * t;
    case BlendCurve::EaseOut: return 1.0f - (1.0f - t) * (1.0f - t);
    default: return t;
    }
}

float
Dot4(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}

void
Normalize4(float *q)
{
    const float len = std::sqrt(Dot4(q, q));
    if (len > 0) {
        for (int k = 0; k < 4; ++k)
            q[k] = q[k] / len;
    }
}

// One component of a critically damped spring, in tick time.
void
SmoothDamp(float &current, float &velocity, float target, float omega, float e,
           float dt)
{
    const float change = current - target;
    const float temp = (velocity + omega * change) * dt;
    velocity = (velocity - omega * temp) * e;
    float out = target + (change + temp) * e;
    if ((target - current > 0) == (out > target)) { // never overshoots
        out = target;
        velocity = 0;
    }
    current = out;
}

// From \p a toward \p b; Bool and Int cannot blend and keep \p a.
Value
Lerp(const Value &a, const Value &b, float t)
{
    const int n = ValueTypeFloatCount(a.type);
    if (!n)
        return a;
    Value out = a;
    const float sign =
        a.type == ValueType::Quatf && Dot4(a.f, b.f) < 0 ? -1.0f : 1.0f;
    for (int k = 0; k < n; ++k)
        out.f[k] = a.f[k] + (sign * b.f[k] - a.f[k]) * t;
    if (a.type == ValueType::Quatf)
        Normalize4(out.f);
    return out;
}

// Converts \p v to \p hostKind and sets the input. Float math stays in
// float; a double the host wants is the exact widening of the float.
void
Send(Host *host, uint32_t input, uint8_t hostKind, const Value &v)
{
    switch (hostKind) {
    case kHostKindDouble: {
        const double d = double(v.f[0]);
        host->SetRigInput(input, hostKind, &d);
        break;
    }
    case kHostKindFloat:
        host->SetRigInput(input, hostKind, &v.f[0]);
        break;
    case kHostKindBool: {
        const uint8_t b = v.i != 0;
        host->SetRigInput(input, hostKind, &b);
        break;
    }
    case kHostKindInt: {
        const int32_t i = v.i;
        host->SetRigInput(input, hostKind, &i);
        break;
    }
    case kHostKindVec3d: {
        const double d[3] = {double(v.f[0]), double(v.f[1]), double(v.f[2])};
        host->SetRigInput(input, hostKind, d);
        break;
    }
    case kHostKindVec3f: {
        const float f[3] = {v.f[0], v.f[1], v.f[2]};
        host->SetRigInput(input, hostKind, f);
        break;
    }
    case kHostKindMatrix4d: {
        // Row-major, USD row-vector convention: translation in the last row.
        double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (v.type == ValueType::Float3) {
            m[12] = double(v.f[0]);
            m[13] = double(v.f[1]);
            m[14] = double(v.f[2]);
        } else {
            const float x = v.f[0], y = v.f[1], z = v.f[2], w = v.f[3];
            m[0] = double(1.0f - 2.0f * (y * y + z * z));
            m[1] = double(2.0f * (x * y + z * w));
            m[2] = double(2.0f * (z * x - y * w));
            m[4] = double(2.0f * (x * y - z * w));
            m[5] = double(1.0f - 2.0f * (z * z + x * x));
            m[6] = double(2.0f * (y * z + x * w));
            m[8] = double(2.0f * (z * x + y * w));
            m[9] = double(2.0f * (y * z - x * w));
            m[10] = double(1.0f - 2.0f * (x * x + y * y));
        }
        host->SetRigInput(input, hostKind, m);
        break;
    }
    default:
        break;
    }
}

} // namespace

void
detail::Blend::Add(const Value &v, float w)
{
    if (!(w > 0))
        return;
    const int n = ValueTypeFloatCount(v.type);
    if (count == 0) {
        first = v;
        for (int k = 0; k < n; ++k)
            sum[k] = w * v.f[k];
        total = w;
        best = w;
        count = 1;
        return;
    }
    if (!n) {
        if (w > best) {
            first = v;
            best = w;
        }
    } else {
        const float sign =
            v.type == ValueType::Quatf && Dot4(v.f, first.f) < 0 ? -1.0f : 1.0f;
        for (int k = 0; k < n; ++k)
            sum[k] = sum[k] + w * sign * v.f[k];
    }
    total = total + w;
    ++count;
}

bool
detail::Blend::Result(Value *out) const
{
    if (count == 0)
        return false;
    *out = first;
    const int n = ValueTypeFloatCount(first.type);
    if (count == 1 || !n)
        return true;
    for (int k = 0; k < n; ++k)
        out->f[k] = sum[k] / total;
    if (first.type == ValueType::Quatf) {
        if (Dot4(out->f, out->f) > 0)
            Normalize4(out->f);
        else
            *out = first;
    }
    return true;
}

/// Step 6. Host calls go out in a fixed order: MoveCapsule per capsule
/// locomotion in output order, Set or Reset per rig input in ascending
/// input order, one CommitRigInputs if any input was touched, EmitEvent
/// in output order, QuerySensor in sensor order.
void
Brain::Impl::WriteRig()
{
    State &st = state;
    ComputeActivation();
    StepLocomotion();

    size_t i = 0, j = 0;
    while (i < st.targets.size() || j < st.extraTargets.size()) {
        const bool fromProgram =
            j == st.extraTargets.size() ||
            (i < st.targets.size() &&
             st.targets[i].rigInput < st.extraTargets[j].rigInput);
        if (fromProgram) {
            Value v;
            const bool has = BrainValue(uint32_t(i), &v);
            FinishTarget(st.targets[i], has ? &v : nullptr);
            ++i;
        } else {
            FinishTarget(st.extraTargets[j], nullptr);
            ++j;
        }
    }
    if (rigTouched && host)
        host->CommitRigInputs();
    // A drag-only target with nothing left to do is dropped, so the state
    // does not depend on drags that are over.
    st.extraTargets.erase(
        std::remove_if(st.extraTargets.begin(), st.extraTargets.end(),
                       [](const TargetState &t) {
                           return t.dragMode == kDragNone && !t.hasLast &&
                                  !t.pending;
                       }),
        st.extraTargets.end());

    FireEvents();
    QuerySensors();
}

/// Activation weight per output, in [0, 1]. An always output is 1. A
/// state holds its onEnter and onUpdate outputs for as long as it is
/// active, and its onExit outputs for the one tick on which it exits.
/// During a cross-fade the state left fades 1 -> 0 and the state entered
/// 0 -> 1 along the curve; an output both hold stays at 1. A nested
/// machine's outputs are scaled by its parent state's weight, and the
/// machine under a state that is fading out fades with it, frozen at the
/// state it was in. Several holders of one output take the maximum.
void
Brain::Impl::ComputeActivation()
{
    const Program &p = *program;
    for (size_t o = 0; o < p.outputs.size(); ++o) {
        activation[o] = p.outputs[o].always || exitPulse[o] ? 1.0f : 0.0f;
        mark[o] = 0;
    }
    stamp = 0;
    if (p.entryMachine != kNone)
        AccumMachine(p.entryMachine, 1.0f);
}

void
Brain::Impl::AccumMachine(uint32_t m, float scale)
{
    const MachineState &ms = state.machines[m];
    const uint32_t s = ms.active != kNone ? ms.active : ms.last;
    if (s == kNone)
        return;
    if (!ms.blend.active || ms.blend.from == s) {
        AccumState(s, scale);
        return;
    }
    const float c =
        Curve(ms.blend.curve, float(ms.blend.elapsed) / float(ms.blend.ticks));
    const uint32_t mine = ++stamp;
    for (uint32_t o : stateHold[s])
        mark[o] = mine;
    const float out = scale * (1.0f - c);
    for (uint32_t o : stateHold[ms.blend.from]) {
        const float w = mark[o] == mine ? scale : out;
        if (w > activation[o])
            activation[o] = w;
    }
    const uint32_t child = program->states[ms.blend.from].childMachine;
    if (child != kNone)
        AccumMachine(child, out);
    AccumState(s, scale * c);
}

void
Brain::Impl::AccumState(uint32_t s, float weight)
{
    for (uint32_t o : stateHold[s])
        if (weight > activation[o])
            activation[o] = weight;
    const uint32_t child = program->states[s].childMachine;
    if (child != kNone)
        AccumMachine(child, weight);
}

/// Locomotion: the move ref scaled by maxSpeed, its length clamped to
/// maxSpeed, then the velocity changes by at most maxAccel * dt per tick.
/// Capsule hands the velocity to Host::MoveCapsule here. Procedural
/// writes it to its root input, if it names one, through BrainValue.
/// RootMotion and Learned compute it and send it nowhere: the rig ops
/// they drive belong to a later phase. turnRate and deterministic are
/// not read. An inactive locomotion forgets its velocity.
void
Brain::Impl::StepLocomotion()
{
    const Program &p = *program;
    for (size_t o = 0; o < p.outputs.size(); ++o) {
        const OutputDef &od = p.outputs[o];
        if (od.kind != OutputKind::Locomotion)
            continue;
        float *vel = state.outputs[o].velocity;
        if (!(activation[o] > 0)) {
            vel[0] = vel[1] = vel[2] = 0;
            continue;
        }
        const Value &move = Resolve(od.move);
        float want[3];
        if (move.type == ValueType::Float2) {
            want[0] = move.f[0] * od.maxSpeed;
            want[1] = 0;
            want[2] = move.f[1] * od.maxSpeed;
        } else {
            for (int k = 0; k < 3; ++k)
                want[k] = move.f[k] * od.maxSpeed;
        }
        const float speed = std::sqrt(want[0] * want[0] + want[1] * want[1] +
                                      want[2] * want[2]);
        if (speed > od.maxSpeed) {
            const float s = od.maxSpeed / speed;
            for (int k = 0; k < 3; ++k)
                want[k] = want[k] * s;
        }
        const float dv[3] = {want[0] - vel[0], want[1] - vel[1], want[2] - vel[2]};
        const float dist = std::sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        const float step = od.maxAccel * dt;
        if (dist > step) {
            const float s = step / dist;
            for (int k = 0; k < 3; ++k)
                vel[k] = vel[k] + dv[k] * s;
        } else {
            for (int k = 0; k < 3; ++k)
                vel[k] = want[k];
        }
        if (od.mode == LocomotionMode::Capsule && host)
            host->MoveCapsule(vel, dt);
    }
}

/// The brain's own value for program target \p t, before any drag.
/// ValidateProgram holds that the outputs of one input are of one kind:
/// RigBindings of one value type (blended by weight), LayerDrives (the
/// largest influence), or procedural Locomotions (the lowest active
/// output's velocity).
bool
Brain::Impl::BrainValue(uint32_t t, Value *out)
{
    const Program &p = *program;
    const uint32_t begin = targetFirst[t], end = targetFirst[t + 1];
    Blend blend;
    bool anyHeld = false;
    bool layer = false, root = false;
    float layerValue = 0;
    Value rootValue;
    for (uint32_t k = begin; k < end; ++k) {
        const uint32_t o = targetOutputs[k];
        switch (p.outputs[o].kind) {
        case OutputKind::RigBinding:
            UpdateBinding(o, &blend, &anyHeld);
            break;
        case OutputKind::LayerDrive: {
            // Several drives of one layer: the largest influence is written.
            float influence;
            if (UpdateLayerDrive(o, &influence)) {
                if (!layer || influence > layerValue)
                    layerValue = influence;
                layer = true;
            }
            break;
        }
        case OutputKind::Locomotion:
            if (!root && activation[o] > 0) {
                const float *vel = state.outputs[o].velocity;
                rootValue = Value::Float3(vel[0], vel[1], vel[2]);
                root = true;
            }
            break;
        default:
            break;
        }
    }
    const bool taken = blend.count > 0;
    for (uint32_t k = begin; k < end; ++k) {
        const uint32_t o = targetOutputs[k];
        if (p.outputs[o].kind != OutputKind::RigBinding)
            continue;
        OutputState &os = state.outputs[o];
        if (!taken) {
            if (anyHeld && os.held)
                blend.Add(os.lastValue, 1.0f);
        } else if (!(activation[o] > 0)) {
            // An active binding took the input: held values let go.
            os.held = false;
            os.hasLast = false;
            os.lastValue = Value();
        }
    }
    if (blend.Result(out))
        return true;
    if (layer) {
        *out = Value::Float(layerValue);
        return true;
    }
    if (root) {
        *out = rootValue;
        return true;
    }
    return false;
}

/// One RigBinding's contribution: its source value (smoothed when
/// smoothing > 0; the first active tick snaps) at weight activation *
/// weight ref. The brain cannot read the rig's authored value through
/// Host, so a binding that fades out alone does not fade toward it: its
/// value is written unscaled while its activation is above 0, and the
/// input is reset once when it reaches 0. Inactive with holdOnExit, it
/// keeps its last value at full weight until an active binding has the
/// input.
void
Brain::Impl::UpdateBinding(uint32_t o, Blend *blend, bool *anyHeld)
{
    const OutputDef &od = program->outputs[o];
    OutputState &os = state.outputs[o];
    const float act = activation[o];
    if (!(act > 0)) {
        os.smoothOn = false;
        for (int k = 0; k < 4; ++k)
            os.smoothValue[k] = os.smoothVel[k] = 0;
        if (od.holdOnExit && os.hasLast) {
            os.held = true;
            *anyHeld = true;
        } else {
            os.held = false;
            os.hasLast = false;
            os.lastValue = Value();
        }
        return;
    }
    Value v = Resolve(od.source);
    const int n = ValueTypeFloatCount(v.type);
    if (od.smoothing > 0 && n) {
        if (!os.smoothOn) {
            os.smoothOn = true;
            for (int k = 0; k < n; ++k) {
                os.smoothValue[k] = v.f[k];
                os.smoothVel[k] = 0;
            }
        } else {
            const float omega = 2.0f / od.smoothing;
            const float x = omega * dt;
            const float e = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
            const float sign =
                v.type == ValueType::Quatf && Dot4(v.f, os.smoothValue) < 0
                    ? -1.0f
                    : 1.0f;
            for (int k = 0; k < n; ++k)
                SmoothDamp(os.smoothValue[k], os.smoothVel[k], sign * v.f[k],
                           omega, e, dt);
            if (v.type == ValueType::Quatf)
                Normalize4(os.smoothValue);
        }
        for (int k = 0; k < n; ++k)
            v.f[k] = os.smoothValue[k];
    }
    os.lastValue = v;
    os.hasLast = true;
    os.held = false;
    const float weight =
        od.weight.kind == RefKind::None ? 1.0f : Resolve(od.weight).f[0];
    blend->Add(v, act * weight);
}

/// One LayerDrive: its target is the clamped source (or `value`) times
/// the activation, 0 when inactive. The influence moves toward it by
/// (rangeMax - rangeMin) / fadeTicks per tick; fadeTicks 0 snaps. False
/// when the drive is not writing: an inactive drive stops on the tick its
/// influence reaches 0, and that tick resets the input instead of
/// writing 0.
bool
Brain::Impl::UpdateLayerDrive(uint32_t o, float *influence)
{
    const OutputDef &od = program->outputs[o];
    OutputState &os = state.outputs[o];
    const float act = activation[o];
    const bool active = act > 0;
    float target = 0;
    if (active) {
        float v = od.source.kind == RefKind::None ? od.value
                                                  : Resolve(od.source).f[0];
        if (v < od.rangeMin)
            v = od.rangeMin;
        if (v > od.rangeMax)
            v = od.rangeMax;
        target = v * act;
    }
    if (od.fadeTicks == 0) {
        os.influence = target;
    } else {
        float step = (od.rangeMax - od.rangeMin) / float(od.fadeTicks);
        if (step < 0)
            step = -step;
        const float d = target - os.influence;
        if (d > step)
            os.influence = os.influence + step;
        else if (d < -step)
            os.influence = os.influence - step;
        else
            os.influence = target;
    }
    if (active) {
        os.writing = true;
    } else if (!(os.influence > 0 || os.influence < 0)) {
        os.writing = false;
        os.influence = 0;
    }
    *influence = os.influence;
    return os.writing;
}

/// Applies the drag override and sends the input. Held: the dragged value
/// replaces the brain's. Released on tick R with N release blend ticks:
/// ticks R .. R + N - 2 write lerp(dragged, brain, k / N) for k = 1 ..
/// N - 1, and tick R + N - 1 writes the brain's value itself and ends the
/// override. With no brain value the dragged value holds through the
/// blend and the last tick resets the input. An input with no value and a
/// Set behind it is reset once.
void
Brain::Impl::FinishTarget(TargetState &t, const Value *brainValue)
{
    Value v;
    bool has = false;
    if (t.dragMode == kDragHeld) {
        v = t.dragValue;
        has = true;
    } else if (t.dragMode == kDragReleasing) {
        const uint32_t n = program->manipReleaseBlendTicks;
        ++t.releaseK;
        if (t.releaseK >= n) {
            if (brainValue) {
                v = *brainValue;
                has = true;
            }
            t.dragMode = kDragNone;
            t.dragValue = Value();
            t.releaseK = 0;
        } else {
            v = brainValue && brainValue->type == t.dragValue.type
                    ? Lerp(t.dragValue, *brainValue, float(t.releaseK) / float(n))
                    : t.dragValue;
            has = true;
        }
    } else if (brainValue) {
        v = *brainValue;
        has = true;
    }
    if (has) {
        if (host)
            Send(host, t.rigInput, t.hostKind, v);
        t.last = v;
        t.hasLast = true;
        rigTouched = true;
    } else if (t.hasLast) {
        if (host)
            host->ResetRigInput(t.rigInput);
        t.last = Value();
        t.hasLast = false;
        rigTouched = true;
    }
}

/// Events: evaluated while the output is active; an inactive event
/// forgets its previous trigger, so becoming active with the trigger
/// already true is a rising edge. windowTicks W: an event that fired on
/// tick T cannot fire again before tick T + W; an edge inside the window
/// is dropped, not deferred.
void
Brain::Impl::FireEvents()
{
    const Program &p = *program;
    State &st = state;
    for (size_t o = 0; o < p.outputs.size(); ++o) {
        const OutputDef &od = p.outputs[o];
        if (od.kind != OutputKind::Event)
            continue;
        OutputState &os = st.outputs[o];
        if (!(activation[o] > 0)) {
            os.prevTrigger = false;
            continue;
        }
        const bool trigger = Resolve(od.trigger).i != 0;
        bool fire = false;
        switch (od.edge) {
        case EventEdge::Rising: fire = trigger && !os.prevTrigger; break;
        case EventEdge::Falling: fire = !trigger && os.prevTrigger; break;
        default: fire = trigger; break;
        }
        os.prevTrigger = trigger;
        if (fire && od.windowTicks > 0 && os.lastFire != 0 &&
            st.tick - os.lastFire < od.windowTicks)
            fire = false;
        if (!fire)
            continue;
        os.lastFire = st.tick;
        if (!host)
            continue;
        for (size_t k = 0; k < od.payloadSlots.size(); ++k)
            payload[k] = st.slots[od.payloadSlots[k]];
        host->EmitEvent(uint32_t(o), payload.data(), od.payloadSlots.size());
    }
}

/// Sensors are queried on ticks divisible by periodTicks. A replayed
/// answer injected for this tick is taken instead, and the host is not
/// asked. Either way the answer lands in the slot on the next tick. An
/// answer of another type, or with a NaN or infinite component or
/// confidence, is no answer.
void
Brain::Impl::QuerySensors()
{
    const Program &p = *program;
    State &st = state;
    for (size_t s = 0; s < p.sensors.size(); ++s) {
        SensorState &ss = st.sensors[s];
        const ValueType type = p.slots[p.sensors[s].resultSlot].type;
        bool got = false;
        Value answer;
        float confidence = 1;
        if (ss.hasInjected) {
            answer = ss.injected;
            confidence = ss.injectedConfidence;
            got = true;
            ss.hasInjected = false;
            ss.injected = Value();
            ss.injectedConfidence = 1;
        } else if (host && st.tick % p.sensors[s].periodTicks == 0) {
            got = host->QuerySensor(uint32_t(s), &answer, &confidence) &&
                  answer.type == type && IsFinite(answer) &&
                  std::isfinite(confidence);
            if (got)
                answer = Canon(answer);
        }
        if (!got)
            continue;
        ss.hasAnswer = true;
        ss.answer = answer;
        ss.confidence = confidence;
        if (recording) {
            InputEvent e;
            e.kind = InputEvent::Kind::SensorAnswer;
            e.tick = st.tick;
            e.index = uint32_t(s);
            e.confidence = confidence;
            e.value = answer;
            events.push_back(e);
        }
    }
}

} // namespace brain
