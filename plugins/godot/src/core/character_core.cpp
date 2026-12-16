#include "core/character_core.h"

#include <cstring>

namespace usdbrain {

EngineHooks::~EngineHooks() = default;
void EngineHooks::BeforeTick(CharacterCore &) {}
void EngineHooks::MoveCapsule(const float[3], float) {}
bool EngineHooks::QuerySensor(uint32_t, brain_value *, float *) { return false; }
void EngineHooks::DragReleased(uint32_t, const brain_value &, uint8_t) {}
void EngineHooks::OnEvent(uint32_t, uint8_t, const brain_value *, size_t) {}
void EngineHooks::AfterStep(CharacterCore &) {}

std::unique_ptr<CharacterCore>
CharacterCore::Create(std::shared_ptr<const ProgramInfo> program,
                      std::unique_ptr<RigBackend> rig, EngineHooks *hooks, uint64_t seed,
                      std::string *error)
{
    const auto fail = [error](const std::string &why) {
        if (error)
            *error = why;
        return nullptr;
    };
    if (!program)
        return fail("no program");
    if (!rig && !program->IsRigless())
        return fail("the program was compiled against a rig, and no rig was given");
    if (rig) {
        std::string why;
        if (!rig->Bind(*program, &why))
            return fail(why);
    }

    auto core = std::make_unique<CharacterCore>(_FactoryTag(0));
    CharacterCore &c = *core;
    c._program = std::move(program);
    c._rig = std::move(rig);
    c._hooks = hooks;
    c._clock.SetRate(c._program->GetTickRate());

    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &c;
    host.set_rig_input = &CharacterCore::CSetRigInput;
    host.reset_rig_input = &CharacterCore::CResetRigInput;
    host.commit_rig_inputs = &CharacterCore::CCommitRigInputs;
    host.query_sensor = &CharacterCore::CQuerySensor;
    host.emit_event = &CharacterCore::CEmitEvent;
    host.move_capsule = &CharacterCore::CMoveCapsule;
#if defined(USDBRAIN_GODOT_HAS_DRAG_RELEASED)
    host.drag_released = &CharacterCore::CDragReleased;
#endif
    char *cError = nullptr;
    c._brain = brain_create(c._program->Get(), &host, seed, &cError);
    if (!c._brain)
        return fail(TakeCString(cError));

    c._rigValues.resize(c._rig ? c._rig->GetInputCount() : 0);
    const size_t eventOutputs = c._program->GetEventOutputs().size();
    c._events.reserve(2 * eventOutputs + 2);
    c._payloads.reserve(8 * (2 * eventOutputs + 2));
    c._held.reserve(c._program->GetChannels().size());
    c._resets.reserve(c._rigValues.size());
    const size_t joints = c._rig ? c._rig->GetJointCount() : 0;
    c._previous.resize(joints);
    c._current.resize(joints);
    c.CapturePose();
    c._previous = c._current;
    return core;
}

CharacterCore::~CharacterCore()
{
    brain_destroy(_brain);
}

void
CharacterCore::SetRigSpace(const RigSpace &space)
{
    _space = space;
    CapturePose();
    _previous = _current;
}

bool
CharacterCore::PushInput(uint32_t channel, uint32_t source, const brain_value &value)
{
    return brain_push_input_from(_brain, channel, source, &value) != 0;
}

bool
CharacterCore::SetHeldInput(uint32_t channel, uint32_t source, const brain_value &value)
{
    const auto &channels = _program->GetChannels();
    if (channel >= channels.size() || channels[channel].out ||
        channels[channel].type != value.type || source >= _program->GetSources().size() ||
        !IsFinite(value))
        return false;
    for (Held &h : _held)
        if (h.channel == channel && h.source == source) {
            h.value = value;
            return true;
        }
    _held.push_back({channel, source, value});
    return true;
}

bool
CharacterCore::ClearHeldInput(uint32_t channel, uint32_t source)
{
    for (size_t i = 0; i < _held.size(); ++i)
        if (_held[i].channel == channel && _held[i].source == source) {
            _held.erase(_held.begin() + long(i));
            return true;
        }
    return false;
}

void
CharacterCore::ClearHeldInputs()
{
    _held.clear();
}

uint32_t
CharacterCore::Advance(double deltaSeconds)
{
    _bindings.NoteFrame();
    const uint32_t due = _clock.Advance(deltaSeconds);
    uint32_t ran = 0;
    for (; ran < due; ++ran)
        if (!Step())
            break;
    return ran;
}

bool
CharacterCore::Step()
{
    if (brain_is_failed(_brain))
        return false;
    for (const Held &h : _held)
        brain_push_input_from(_brain, h.channel, h.source, &h.value);
    _bindings.PushStep(_brain);
    if (_hooks)
        _hooks->BeforeTick(*this);

    _events.clear();
    _payloads.clear();
    brain_tick(_brain);
    if (brain_is_failed(_brain)) {
        _events.clear();
        _payloads.clear();
        return false;
    }

    if (_rig) {
        if (_rig->Evaluate()) {
            _rig->FeedTaps(_brain);
            std::swap(_previous, _current);
            CapturePose();
        } else {
            ++_rigFailures;
            _previous = _current;
        }
    }

    if (_hooks)
        for (const QueuedEvent &e : _events)
            _hooks->OnEvent(e.output, e.phase, e.count ? &_payloads[e.first] : nullptr,
                            e.count);
    _events.clear();
    _payloads.clear();
    if (_hooks)
        _hooks->AfterStep(*this);
    return true;
}

void
CharacterCore::CapturePose()
{
    if (!_rig || _current.empty())
        return;
    if (!_rig->ReadJointPoses(_space, _current.data()))
        _current = _previous;
}

Xform
CharacterCore::InterpolateJoint(size_t joint, float alpha) const
{
    if (joint >= _current.size())
        return Xform();
    return Interpolate(_previous[joint], _current[joint], alpha);
}

bool
CharacterCore::GetRigInputValue(uint32_t input, uint8_t *hostKind, const void **data) const
{
    if (input >= _rigValues.size() || _rigValues[input].kind == 0xff)
        return false;
    if (hostKind)
        *hostKind = _rigValues[input].kind;
    if (data)
        *data = _rigValues[input].bytes;
    return true;
}

size_t
CharacterCore::Snapshot(std::vector<uint8_t> *out) const
{
    const size_t need = brain_snapshot(_brain, nullptr, 0);
    if (need == 0) {
        out->clear();
        return 0;
    }
    out->resize(need);
    const size_t wrote = brain_snapshot(_brain, out->data(), out->size());
    if (wrote > out->size()) {
        out->clear();
        return 0;
    }
    out->resize(wrote);
    return wrote;
}

bool
CharacterCore::Restore(const uint8_t *bytes, size_t size)
{
    if (!brain_restore(_brain, bytes, size))
        return false;
    const uint32_t pending = brain_pending_rig_resets(_brain, nullptr, 0);
    _resets.resize(pending);
    if (pending)
        brain_pending_rig_resets(_brain, _resets.data(), pending);
    if (_rig && pending) {
        for (uint32_t input : _resets) {
            _rig->ResetInput(input);
            if (input < _rigValues.size())
                _rigValues[input].kind = 0xff;
        }
        _rig->Commit();
    }
    _previous = _current;
    _events.clear();
    _payloads.clear();
    return true;
}

bool
CharacterCore::IsFailed() const
{
    return brain_is_failed(_brain) != 0;
}

std::string
CharacterCore::GetLastError() const
{
    if (brain_is_failed(_brain)) {
        const char *text = brain_last_error(_brain);
        return text ? std::string(text) : std::string();
    }
    return _rig ? _rig->GetLastError() : std::string();
}

uint64_t
CharacterCore::GetTickCount() const
{
    return brain_tick_count(_brain);
}

int BRAIN_C_CALL
CharacterCore::CSetRigInput(void *ctx, uint32_t input, uint8_t hostKind, const void *value)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    const size_t size = HostKindSize(hostKind);
    if (input < c._rigValues.size() && size != 0 && value) {
        c._rigValues[input].kind = hostKind;
        std::memcpy(c._rigValues[input].bytes, value, size);
    }
    return c._rig && c._rig->SetInput(input, hostKind, value) ? 1 : 0;
}

int BRAIN_C_CALL
CharacterCore::CResetRigInput(void *ctx, uint32_t input)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    if (input < c._rigValues.size())
        c._rigValues[input].kind = 0xff;
    return c._rig && c._rig->ResetInput(input) ? 1 : 0;
}

void BRAIN_C_CALL
CharacterCore::CCommitRigInputs(void *ctx)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    if (c._rig)
        c._rig->Commit();
}

int BRAIN_C_CALL
CharacterCore::CQuerySensor(void *ctx, uint32_t sensor, brain_value *result,
                            float *confidence)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    return c._hooks && c._hooks->QuerySensor(sensor, result, confidence) ? 1 : 0;
}

void BRAIN_C_CALL
CharacterCore::CEmitEvent(void *ctx, uint32_t event, uint8_t phase,
                          const brain_value *payload, size_t payloadCount)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    if (c._events.size() == c._events.capacity() ||
        c._payloads.size() + payloadCount > c._payloads.capacity())
        ++c._queueGrowths;
    QueuedEvent e;
    e.output = event;
    e.phase = phase;
    e.first = uint32_t(c._payloads.size());
    e.count = uint32_t(payloadCount);
    c._payloads.insert(c._payloads.end(), payload, payload + payloadCount);
    c._events.push_back(e);
}

void BRAIN_C_CALL
CharacterCore::CMoveCapsule(void *ctx, const float velocity[3], float dt)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    if (c._hooks)
        c._hooks->MoveCapsule(velocity, dt);
}

void BRAIN_C_CALL
CharacterCore::CDragReleased(void *ctx, uint32_t rigInput, const brain_value *value,
                             uint8_t commit)
{
    CharacterCore &c = *static_cast<CharacterCore *>(ctx);
    if (c._hooks && value)
        c._hooks->DragReleased(rigInput, *value, commit);
}

} // namespace usdbrain
