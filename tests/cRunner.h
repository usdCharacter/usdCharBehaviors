#ifndef USDBRAIN_TESTS_C_RUNNER_H
#define USDBRAIN_TESTS_C_RUNNER_H

/// Runner over the C API: brain_load of a .brainexec image, brain_create
/// with C callbacks that write the same HostLog lines as LogHost. A test
/// that includes this links brain_c. Header-only.

#include "brain_c.h"

#include "e2eSupport.h"

namespace e2e {

inline brain_value
ToC(const Value &v)
{
    brain_value c;
    std::memset(&c, 0, sizeof(c));
    c.type = uint8_t(v.type);
    c.i = v.i;
    for (int k = 0; k < 4; ++k)
        c.f[k] = v.f[k];
    return c;
}

inline Value
FromC(const brain_value &c)
{
    Value v;
    v.type = ValueType(c.type);
    v.i = c.i;
    for (int k = 0; k < 4; ++k)
        v.f[k] = c.f[k];
    return v;
}

namespace cHost {

inline int
SetRigInput(void *ctx, uint32_t input, uint8_t hostKind, const void *value)
{
    HostLog *log = static_cast<HostLog *>(ctx);
    log->Set(input, hostKind, value);
    return log->acceptRigWrites;
}

inline int
ResetRigInput(void *ctx, uint32_t input)
{
    HostLog *log = static_cast<HostLog *>(ctx);
    log->Reset(input);
    return log->acceptRigWrites;
}

inline void
CommitRigInputs(void *ctx)
{
    static_cast<HostLog *>(ctx)->Commit();
}

inline int
QuerySensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    Value value;
    if (!static_cast<HostLog *>(ctx)->Query(sensor, &value, confidence))
        return 0;
    *result = ToC(value);
    return 1;
}

inline void
EmitEvent(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
          size_t payloadCount)
{
    std::vector<Value> values(payloadCount);
    for (size_t k = 0; k < payloadCount; ++k)
        values[k] = FromC(payload[k]);
    static_cast<HostLog *>(ctx)->Event(event, phase, values.data(), payloadCount);
}

inline void
MoveCapsule(void *ctx, const float velocity[3], float dt)
{
    static_cast<HostLog *>(ctx)->Capsule(velocity, dt);
}

inline void
DragReleased(void *ctx, uint32_t rigInput, const brain_value *value,
             uint8_t commit)
{
    static_cast<HostLog *>(ctx)->Released(rigInput, FromC(*value), commit);
}

/// A brain_host whose every callback logs to \p log.
inline brain_host
Make(HostLog *log)
{
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = log;
    host.set_rig_input = SetRigInput;
    host.reset_rig_input = ResetRigInput;
    host.commit_rig_inputs = CommitRigInputs;
    host.query_sensor = QuerySensor;
    host.emit_event = EmitEvent;
    host.move_capsule = MoveCapsule;
    host.drag_released = DragReleased;
    return host;
}

} // namespace cHost

class CRunner : public Runner {
public:
    /// \p program is the C++ reading of the same \p bytes; only the log
    /// uses it (sensor result types). Null with the reason printed when
    /// the C API refuses the image.
    static std::unique_ptr<CRunner>
    Create(const std::vector<uint8_t> &bytes, const Program &program,
           uint64_t seed)
    {
        std::unique_ptr<CRunner> runner = std::make_unique<CRunner>(_FactoryTag(0));
        runner->log.Bind(program);
        char *error = nullptr;
        runner->_program = brain_load(bytes.data(), bytes.size(), &error);
        if (!runner->_program) {
            std::printf("brain_load: %s\n", error ? error : "(no reason)");
            brain_free_string(error);
            return nullptr;
        }
        const brain_host host = cHost::Make(&runner->log);
        runner->_brain = brain_create(runner->_program, &host, seed, &error);
        if (!runner->_brain) {
            std::printf("brain_create: %s\n", error ? error : "(no reason)");
            brain_free_string(error);
            return nullptr;
        }
        return runner;
    }

    ~CRunner() override
    {
        brain_destroy(_brain);
        brain_program_free(_program);
    }

    bool
    Push(uint32_t channel, uint32_t source, const Value &value) override
    {
        const brain_value v = ToC(value);
        return brain_push_input_from(_brain, channel, source, &v) != 0;
    }

    bool
    Drag(uint32_t rigInput, const Value &value, bool held) override
    {
        const brain_value v = ToC(value);
        return brain_push_drag(_brain, rigInput, &v, held) != 0;
    }

    bool
    Tap(uint32_t tap, const Value &value) override
    {
        const brain_value v = ToC(value);
        return brain_feed_tap(_brain, tap, &v) != 0;
    }

    void
    Tick() override
    {
        log.lines.push_back("tick " +
                            std::to_string(brain_tick_count(_brain) + 1));
        brain_tick(_brain);
    }

    uint64_t
    GetTick() const override
    {
        return brain_tick_count(_brain);
    }

    Value
    GetSlot(uint32_t slot) const override
    {
        brain_value v;
        if (!brain_get_slot(_brain, slot, &v))
            return Value();
        return FromC(v);
    }

    uint32_t
    GetActiveState(uint32_t machine) const override
    {
        return brain_get_active_state(_brain, machine);
    }

    std::vector<uint8_t>
    Snapshot() const override
    {
        std::vector<uint8_t> bytes(brain_snapshot(_brain, nullptr, 0));
        brain_snapshot(_brain, bytes.data(), bytes.size());
        return bytes;
    }

    bool
    Restore(const std::vector<uint8_t> &bytes) override
    {
        return brain_restore(_brain, bytes.data(), bytes.size()) != 0;
    }

    brain_program *
    GetProgram() const
    {
        return _program;
    }

    brain_instance *
    GetBrain() const
    {
        return _brain;
    }

private:
    /// Create's key to the constructor.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    explicit CRunner(_FactoryTag) {}

private:
    brain_program *_program = nullptr;
    brain_instance *_brain = nullptr;
};

} // namespace e2e

#endif
