#ifndef USDBRAIN_TESTS_E2E_SUPPORT_H
#define USDBRAIN_TESTS_E2E_SUPPORT_H

/// Shared by the end-to-end tests: a check macro, FNV-1a, a host that
/// logs every call it receives as text holding the exact bytes it was
/// given, and Runner, one brain behind an interface the C++ runtime and
/// the C API both implement (cRunner.h), so one script can drive either.
/// Header-only.

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace e2e {

using namespace brain;

inline int &
Failures()
{
    static int failures = 0;
    return failures;
}

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++e2e::Failures();                                               \
        }                                                                    \
    } while (0)

/// CHECK that also prints a formatted note when it fails.
#define CHECK_MSG(condition, ...)                                            \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #condition); \
            std::printf(__VA_ARGS__);                                        \
            std::printf("\n");                                               \
            ++e2e::Failures();                                               \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (Failures()) {
        std::printf("%s: %d check(s) FAILED\n", name, Failures());
        return 1;
    }
    std::printf("%s: ok\n", name);
    return 0;
}

inline bool
Contains(const std::string &text, const char *part)
{
    const bool found = text.find(part) != std::string::npos;
    if (!found)
        std::printf("  expected \"%s\" in: %s\n", part, text.c_str());
    return found;
}

inline constexpr uint64_t kFnvBasis = 0xcbf29ce484222325ull;

/// FNV-1a 64 of \p size bytes, continuing from \p hash.
inline uint64_t
Fnv(const void *data, size_t size, uint64_t hash = kFnvBasis)
{
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ bytes[i]) * 0x100000001b3ull;
    return hash;
}

inline uint64_t
Fnv(const std::string &text, uint64_t hash = kFnvBasis)
{
    // The terminator separates one line from the next.
    return Fnv(text.c_str(), text.size() + 1, hash);
}

inline std::string
Hex(const void *data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    std::string text;
    text.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        text += digits[bytes[i] >> 4];
        text += digits[bytes[i] & 15];
    }
    return text;
}

/// Bytes of one element of a rig host value kind (numbered as
/// rigExec::RigExecHostValueKind); 0 for a kind the brain never writes.
inline size_t
HostKindSize(uint8_t hostKind)
{
    switch (hostKind) {
    case 0: return sizeof(double);
    case 1: return sizeof(float);
    case 2: return sizeof(uint8_t);
    case 3: return sizeof(int32_t);
    case 4: return 16 * sizeof(double);
    case 6: return 3 * sizeof(double);
    case 7: return 3 * sizeof(float);
    default: return 0;
    }
}

/// A value as text: its type, integer and the bits of its four floats.
inline std::string
ValueText(const Value &v)
{
    char head[32];
    std::snprintf(head, sizeof(head), "%u:%d:", unsigned(uint8_t(v.type)),
                  int(v.i));
    return head + Hex(v.f, sizeof(v.f));
}

/// The answer the test hosts give to query number \p query of sensor
/// \p sensor whose result slot is of \p type: none on every third query,
/// otherwise a value and a confidence that depend only on the arguments.
inline bool
SensorAnswer(uint32_t sensor, uint64_t query, ValueType type, Value *result,
             float *confidence)
{
    if (query % 3 == 2)
        return false;
    const float base = float(sensor + 1) + float(query % 16) * 0.25f;
    Value v = Value::Zero(type);
    switch (type) {
    case ValueType::Bool:
    case ValueType::Event:
        v.i = int32_t(query & 1);
        break;
    case ValueType::Int:
        v.i = int32_t(sensor * 100 + query);
        break;
    case ValueType::Quatf:
        v = Value::Quatf(0, 0, query & 1 ? 1.0f : 0.0f, query & 1 ? 0.0f : 1.0f);
        break;
    default:
        for (int k = 0; k < ValueTypeFloatCount(type); ++k)
            v.f[k] = base + float(k);
        break;
    }
    *result = v;
    *confidence = 0.25f + float(query % 4) * 0.25f;
    return true;
}

/// What a test host saw, one line per call, in call order. Each line
/// holds every byte the call was handed, so two equal logs mean two
/// bit-identical call sequences. The C++ host below and the C callbacks
/// of cRunner.h write through the same functions.
struct HostLog {
    std::vector<std::string> lines;
    /// Result slot type per sensor, for SensorAnswer.
    std::vector<ValueType> sensorTypes;
    std::vector<uint64_t> sensorQueries;
    /// What SetRigInput and ResetRigInput answer; the brain ignores it.
    bool acceptRigWrites = true;
    /// Per rig input, the last value set since its last reset.
    std::map<uint32_t, std::string> rig;

    void
    Bind(const Program &program)
    {
        sensorTypes.clear();
        for (const SensorDef &sensor : program.sensors)
            sensorTypes.push_back(program.slots[sensor.resultSlot].type);
        sensorQueries.assign(sensorTypes.size(), 0);
    }

    void
    Set(uint32_t input, uint8_t hostKind, const void *data)
    {
        const std::string value = "kind " + std::to_string(unsigned(hostKind)) +
                                  " " + Hex(data, HostKindSize(hostKind));
        lines.push_back("set " + std::to_string(input) + " " + value);
        rig[input] = value;
    }

    void
    Reset(uint32_t input)
    {
        lines.push_back("reset " + std::to_string(input));
        rig.erase(input);
    }

    /// What the rig holds as pushed, one "input kind bytes" entry per
    /// input that was set and not reset since: the state the brain leaves
    /// the rig's inputs in.
    std::string
    RigState() const
    {
        std::string text;
        for (const auto &entry : rig)
            text += std::to_string(entry.first) + " " + entry.second + "\n";
        return text;
    }

    void
    Commit()
    {
        lines.push_back("commit");
    }

    bool
    Query(uint32_t sensor, Value *result, float *confidence)
    {
        if (sensor >= sensorTypes.size()) {
            lines.push_back("query " + std::to_string(sensor) + " unknown");
            return false;
        }
        const uint64_t query = sensorQueries[sensor]++;
        const bool answered = SensorAnswer(sensor, query, sensorTypes[sensor],
                                           result, confidence);
        lines.push_back("query " + std::to_string(sensor) +
                        (answered ? " " + ValueText(*result) + " " +
                                        Hex(confidence, sizeof(float))
                                  : std::string(" none")));
        return answered;
    }

    /// \p phase is numbered as brain::EventPhase; a plain fire adds
    /// nothing to the line.
    void
    Event(uint32_t output, uint8_t phase, const Value *payload,
          size_t payloadCount)
    {
        std::string line = "event " + std::to_string(output);
        if (phase == uint8_t(EventPhase::Open))
            line += " open";
        else if (phase == uint8_t(EventPhase::Close))
            line += " close";
        else if (phase != uint8_t(EventPhase::Fire))
            line += " phase " + std::to_string(unsigned(phase));
        for (size_t k = 0; k < payloadCount; ++k)
            line += " " + ValueText(payload[k]);
        lines.push_back(line);
    }

    /// \p commit is numbered as brain::ManipCommit.
    void
    Released(uint32_t rigInput, const Value &value, uint8_t commit)
    {
        lines.push_back("released " + std::to_string(rigInput) + " " +
                        ValueText(value) + " commit " +
                        std::to_string(unsigned(commit)));
    }

    void
    Capsule(const float velocity[3], float dt)
    {
        lines.push_back("capsule " + Hex(velocity, 3 * sizeof(float)) + " " +
                        Hex(&dt, sizeof(float)));
    }
};

/// A brain::Host that writes every call to a HostLog.
class LogHost : public Host {
public:
    explicit LogHost(HostLog *log) : _log(log) {}

    bool
    SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override
    {
        _log->Set(input, hostKind, data);
        return _log->acceptRigWrites;
    }

    bool
    ResetRigInput(uint32_t input) override
    {
        _log->Reset(input);
        return _log->acceptRigWrites;
    }

    void
    CommitRigInputs() override
    {
        _log->Commit();
    }

    bool
    QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        return _log->Query(sensor, result, confidence);
    }

    void
    EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
              size_t payloadCount) override
    {
        _log->Event(output, uint8_t(phase), payload, payloadCount);
    }

    void
    MoveCapsule(const float velocity[3], float dt) override
    {
        _log->Capsule(velocity, dt);
    }

    void
    OnDragReleased(uint32_t rigInput, const Value &value,
                   ManipCommit commit) override
    {
        _log->Released(rigInput, value, uint8_t(commit));
    }

private:
    HostLog *_log;
};

/// One brain with a logging host. The log gains a "tick N" line before
/// each tick's calls.
class Runner {
public:
    virtual ~Runner() = default;

    virtual bool Push(uint32_t channel, uint32_t source, const Value &value) = 0;
    virtual bool Drag(uint32_t rigInput, const Value &value, bool held) = 0;
    virtual bool Tap(uint32_t tap, const Value &value) = 0;
    virtual void Tick() = 0;
    virtual uint64_t GetTick() const = 0;
    virtual Value GetSlot(uint32_t slot) const = 0;
    virtual uint32_t GetActiveState(uint32_t machine) const = 0;
    virtual std::vector<uint8_t> Snapshot() const = 0;
    virtual bool Restore(const std::vector<uint8_t> &bytes) = 0;

    HostLog log;

    /// The log lines from the last "tick N" line on, that line excluded.
    std::vector<std::string>
    LastTickLines() const
    {
        size_t first = log.lines.size();
        while (first > 0 && log.lines[first - 1].compare(0, 5, "tick ") != 0)
            --first;
        return std::vector<std::string>(log.lines.begin() + long(first),
                                        log.lines.end());
    }
};

/// Runner over brain::Brain.
class CppRunner : public Runner {
public:
    /// Null with the reason printed when the brain cannot be created.
    static std::unique_ptr<CppRunner>
    Create(std::shared_ptr<const Program> program, uint64_t seed)
    {
        std::unique_ptr<CppRunner> runner =
            std::make_unique<CppRunner>(_FactoryTag(0));
        runner->log.Bind(*program);
        runner->_host = std::make_unique<LogHost>(&runner->log);
        std::string error;
        runner->_brain =
            Brain::Create(std::move(program), runner->_host.get(), seed, &error);
        if (!runner->_brain) {
            std::printf("Brain::Create: %s\n", error.c_str());
            return nullptr;
        }
        return runner;
    }

    bool
    Push(uint32_t channel, uint32_t source, const Value &value) override
    {
        return _brain->PushInput(channel, source, value);
    }

    bool
    Drag(uint32_t rigInput, const Value &value, bool held) override
    {
        return _brain->PushDrag(rigInput, value, held);
    }

    bool
    Tap(uint32_t tap, const Value &value) override
    {
        return _brain->FeedTap(tap, value);
    }

    void
    Tick() override
    {
        log.lines.push_back("tick " + std::to_string(_brain->GetTick() + 1));
        _brain->Tick();
    }

    uint64_t
    GetTick() const override
    {
        return _brain->GetTick();
    }

    Value
    GetSlot(uint32_t slot) const override
    {
        return _brain->GetSlot(slot);
    }

    uint32_t
    GetActiveState(uint32_t machine) const override
    {
        return _brain->GetActiveState(machine);
    }

    std::vector<uint8_t>
    Snapshot() const override
    {
        std::vector<uint8_t> bytes(_brain->Snapshot(nullptr, 0));
        _brain->Snapshot(bytes.data(), bytes.size());
        return bytes;
    }

    bool
    Restore(const std::vector<uint8_t> &bytes) override
    {
        return _brain->Restore(bytes.data(), bytes.size());
    }

    Brain &
    GetBrain()
    {
        return *_brain;
    }

private:
    /// Create's key to the constructor.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    explicit CppRunner(_FactoryTag) {}

private:
    std::unique_ptr<LogHost> _host;
    std::unique_ptr<Brain> _brain;
};

/// xorshift64: the fixed-seed generator the scripted runs draw from.
struct Xorshift {
    uint64_t state;

    explicit Xorshift(uint64_t seed) : state(seed ? seed : 1) {}

    uint64_t
    Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }

    /// True once in \p n draws on average.
    bool
    OneIn(uint32_t n)
    {
        return Next() % n == 0;
    }

    /// A multiple of 1/1000 in [-range, range]: the division of two exact
    /// integers is correctly rounded, so every build makes the same float.
    float
    Unit(int32_t range = 1)
    {
        const int32_t span = 2000 * range + 1;
        return float(int32_t(Next() % uint64_t(span)) - 1000 * range) / 1000.0f;
    }
};

} // namespace e2e

#endif
