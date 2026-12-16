// RigHost over a mock rigExec::RigExecHostInputs: every host kind a brain
// writes reaches SetHostInput with its kind, bytes and a count of one;
// reset and commit are forwarded; a refusal is counted and explained;
// sensors, events and capsule moves go to the other host. MakeRigTable and
// MakeRigPin of the mock's inputs.
#include "brainRig/rigBinding.h"

#include "brainBinary/binary.h"
#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"

#include "rigTestSupport.h"

#include <cstring>
#include <string>
#include <vector>

using namespace brain;
using brainRigTest::Contains;
using rigExec::RigExecHostValueKind;

namespace {

size_t
ElementSize(RigExecHostValueKind kind)
{
    switch (kind) {
    case RigExecHostValueKind::Double:
        return sizeof(double);
    case RigExecHostValueKind::Float:
        return sizeof(float);
    case RigExecHostValueKind::Bool:
        return sizeof(uint8_t);
    case RigExecHostValueKind::Int:
        return sizeof(int32_t);
    case RigExecHostValueKind::Matrix4d:
        return 16 * sizeof(double);
    case RigExecHostValueKind::Vec3d:
        return 3 * sizeof(double);
    case RigExecHostValueKind::Vec3f:
        return 3 * sizeof(float);
    case RigExecHostValueKind::Vec3i:
        return 3 * sizeof(int32_t);
    default:
        return 0;
    }
}

/// Records what it is told. An input takes only a value of its own kind.
class MockInputs : public rigExec::RigExecHostInputs {
public:
    struct Input {
        rigExec::RigExecHostInputInfo info;
        std::vector<uint8_t> bytes;
        size_t count = 0;
        bool set = false;
        int resets = 0;
    };

    void Add(const char *name, RigExecHostValueKind kind)
    {
        Input input;
        input.info.name = name;
        input.info.kind = kind;
        inputs.push_back(input);
    }

    size_t GetHostInputCount() const override { return inputs.size(); }
    const rigExec::RigExecHostInputInfo &
    GetHostInputInfo(size_t input) const override
    {
        return input < inputs.size() ? inputs[input].info : _empty;
    }
    bool FindHostInput(std::string_view name, size_t *input) const override
    {
        for (size_t i = 0; i < inputs.size(); ++i)
            if (inputs[i].info.name == name) {
                *input = i;
                return true;
            }
        return false;
    }
    bool GetHostInputsTime(rigExec::RigExecTicks *) const override
    {
        return false;
    }
    bool SetHostInput(size_t input, const rigExec::RigExecHostValue &value,
                      std::string *error) override
    {
        if (input >= inputs.size()) {
            *error = "no such input";
            return false;
        }
        Input &in = inputs[input];
        if (value.kind != in.info.kind) {
            *error = std::string("expected ") +
                     rigExec::RigExecHostValueKindName(in.info.kind) +
                     ", got " + rigExec::RigExecHostValueKindName(value.kind);
            return false;
        }
        const size_t size = ElementSize(value.kind) * value.count;
        in.bytes.assign(static_cast<const uint8_t *>(value.data),
                        static_cast<const uint8_t *>(value.data) + size);
        in.count = value.count;
        in.set = true;
        return true;
    }
    bool ClearHostInput(size_t, bool, std::string *) override
    {
        ++clears;
        return true;
    }
    bool ResetHostInput(size_t input, std::string *error) override
    {
        if (refuseReset) {
            // A refusal that gives no reason.
            (void)error;
            return false;
        }
        inputs[input].set = false;
        ++inputs[input].resets;
        return true;
    }
    void CommitHostInputs(bool timeMoved) override
    {
        commits.push_back(timeMoved);
    }

    std::vector<Input> inputs;
    std::vector<bool> commits;
    int clears = 0;
    bool refuseReset = false;

private:
    rigExec::RigExecHostInputInfo _empty;
};

/// Records the calls a RigHost forwards.
class OtherHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override
    {
        ++rigCalls;
        return true;
    }
    bool ResetRigInput(uint32_t) override
    {
        ++rigCalls;
        return true;
    }
    void CommitRigInputs() override { ++rigCalls; }
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        lastSensor = sensor;
        if (sensor != 3)
            return false;
        *result = Value::Float3(1, 2, 3);
        *confidence = 0.5f;
        return true;
    }
    void EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount) override
    {
        lastEvent = output;
        lastPhase = phase;
        eventPayload.assign(payload, payload + payloadCount);
    }
    void MoveCapsule(const float velocity[3], float dt) override
    {
        std::memcpy(capsule, velocity, sizeof(capsule));
        capsuleDt = dt;
    }

    int rigCalls = 0;
    uint32_t lastSensor = kNone, lastEvent = kNone;
    EventPhase lastPhase = EventPhase::Fire;
    std::vector<Value> eventPayload;
    float capsule[3] = {0, 0, 0};
    float capsuleDt = 0;
};

template <class T>
bool
Holds(const MockInputs::Input &input, const T &expected)
{
    return input.set && input.count == 1 &&
           input.bytes.size() == sizeof(T) &&
           std::memcmp(input.bytes.data(), &expected, sizeof(T)) == 0;
}

void
TestEveryKind()
{
    MockInputs mock;
    mock.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    mock.Add("/Rig/C.inputs:weight", RigExecHostValueKind::Float);
    mock.Add("/Rig/C.inputs:enabled", RigExecHostValueKind::Bool);
    mock.Add("/Rig/C.inputs:mode", RigExecHostValueKind::Int);
    mock.Add("/Rig/C", RigExecHostValueKind::Matrix4d);
    mock.Add("/Rig/C.inputs:goal", RigExecHostValueKind::Vec3d);
    mock.Add("/Rig/C.inputs:aim", RigExecHostValueKind::Vec3f);
    mock.Add("/Rig/C.inputs:cell", RigExecHostValueKind::Vec3i);
    RigHost host(&mock);

    const double d = 1.25;
    const float f = -0.5f;
    const uint8_t b = 1;
    const int32_t i = -7;
    double m[16];
    for (int k = 0; k < 16; ++k)
        m[k] = k * 0.5;
    const double v3d[3] = {1, 2, 3};
    const float v3f[3] = {4, 5, 6};
    const int32_t v3i[3] = {7, 8, 9};

    CHECK(host.SetRigInput(0, 0, &d));
    CHECK(host.SetRigInput(1, 1, &f));
    CHECK(host.SetRigInput(2, 2, &b));
    CHECK(host.SetRigInput(3, 3, &i));
    CHECK(host.SetRigInput(4, 4, m));
    CHECK(host.SetRigInput(5, 6, v3d));
    CHECK(host.SetRigInput(6, 7, v3f));
    CHECK(host.SetRigInput(7, 17, v3i));
    CHECK(Holds(mock.inputs[0], d));
    CHECK(Holds(mock.inputs[1], f));
    CHECK(Holds(mock.inputs[2], b));
    CHECK(Holds(mock.inputs[3], i));
    CHECK(mock.inputs[4].set && mock.inputs[4].count == 1 &&
          mock.inputs[4].bytes.size() == sizeof(m) &&
          std::memcmp(mock.inputs[4].bytes.data(), m, sizeof(m)) == 0);
    CHECK(mock.inputs[5].bytes.size() == sizeof(v3d) &&
          std::memcmp(mock.inputs[5].bytes.data(), v3d, sizeof(v3d)) == 0);
    CHECK(mock.inputs[6].bytes.size() == sizeof(v3f) &&
          std::memcmp(mock.inputs[6].bytes.data(), v3f, sizeof(v3f)) == 0);
    CHECK(mock.inputs[7].bytes.size() == sizeof(v3i) &&
          std::memcmp(mock.inputs[7].bytes.data(), v3i, sizeof(v3i)) == 0);
    CHECK(host.GetFailureCount() == 0 && host.GetLastError().empty());
    // No write commits by itself.
    CHECK(mock.commits.empty() && host.GetCommitCount() == 0);
}

void
TestResetAndCommit()
{
    MockInputs mock;
    mock.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    RigHost host(&mock);
    const double d = 2;
    CHECK(host.SetRigInput(0, 0, &d));
    CHECK(host.ResetRigInput(0));
    CHECK(!mock.inputs[0].set && mock.inputs[0].resets == 1);

    CHECK(!host.GetTimeMoved());
    host.CommitRigInputs();
    host.SetTimeMoved(true);
    CHECK(host.GetTimeMoved());
    host.CommitRigInputs();
    host.CommitRigInputs();
    host.SetTimeMoved(false);
    host.CommitRigInputs();
    CHECK(mock.commits == std::vector<bool>({false, true, true, false}));
    CHECK(host.GetCommitCount() == 4);
    // A reset never clears: the two are different calls on the rig.
    CHECK(mock.clears == 0);
}

void
TestErrors()
{
    MockInputs mock;
    mock.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    RigHost host(&mock);
    const float f = 1;
    const double d = 1;

    // The rig's own refusal, with its reason and the input's name.
    CHECK(!host.SetRigInput(0, 1, &f));
    CHECK(host.GetFailureCount() == 1);
    CHECK(Contains(host.GetLastError(), "expected double, got float"));
    CHECK(Contains(host.GetLastError(), "/Rig/C.avars:tx"));
    CHECK(Contains(host.GetLastError(), "rig input 0"));
    CHECK(!mock.inputs[0].set);

    // Refused before the rig sees them.
    CHECK(!host.SetRigInput(5, 0, &d));
    CHECK(Contains(host.GetLastError(), "the rig has 1 host inputs"));
    CHECK(!host.SetRigInput(0, 0, nullptr));
    CHECK(Contains(host.GetLastError(), "no value"));
    CHECK(!host.SetRigInput(0, 18, &d));
    CHECK(Contains(host.GetLastError(), "host kind 18"));
    CHECK(!host.SetRigInput(0, 255, &d));
    CHECK(!host.ResetRigInput(9));
    CHECK(Contains(host.GetLastError(), "reset rig input 9"));
    CHECK(host.GetFailureCount() == 6);
    CHECK(!mock.inputs[0].set);

    // A refusal without a reason still explains itself.
    mock.refuseReset = true;
    CHECK(!host.ResetRigInput(0));
    CHECK(Contains(host.GetLastError(), "the rig refused it"));
    CHECK(host.GetFailureCount() == 7);

    // A later success keeps the last error; ClearErrors drops it.
    CHECK(host.SetRigInput(0, 0, &d));
    CHECK(host.GetFailureCount() == 7 && !host.GetLastError().empty());
    host.ClearErrors();
    CHECK(host.GetFailureCount() == 0 && host.GetLastError().empty());

    // No rig at all.
    RigHost unbound(nullptr);
    CHECK(!unbound.SetRigInput(0, 0, &d));
    CHECK(Contains(unbound.GetLastError(), "no rig is bound"));
    CHECK(!unbound.ResetRigInput(0));
    unbound.CommitRigInputs();
    CHECK(unbound.GetFailureCount() == 2 && unbound.GetCommitCount() == 0);
}

void
TestForwarding()
{
    MockInputs mock;
    mock.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    OtherHost other;
    RigHost host(&mock, &other);
    CHECK(host.GetOther() == &other && host.GetInputs() == &mock);

    Value result;
    float confidence = 0;
    CHECK(host.QuerySensor(3, &result, &confidence));
    CHECK(result == Value::Float3(1, 2, 3) && confidence == 0.5f);
    CHECK(!host.QuerySensor(4, &result, &confidence));
    CHECK(other.lastSensor == 4);

    const Value payload[2] = {Value::Int(5), Value::Bool(true)};
    host.EmitEvent(11, EventPhase::Close, payload, 2);
    CHECK(other.lastEvent == 11 && other.lastPhase == EventPhase::Close &&
          other.eventPayload.size() == 2 &&
          other.eventPayload[0] == payload[0] &&
          other.eventPayload[1] == payload[1]);

    const float velocity[3] = {1, 0, -2};
    host.MoveCapsule(velocity, 0.25f);
    CHECK(other.capsule[0] == 1 && other.capsule[2] == -2 &&
          other.capsuleDt == 0.25f);

    // Rig calls stay with the rig.
    const double d = 1;
    CHECK(host.SetRigInput(0, 0, &d));
    CHECK(host.ResetRigInput(0));
    host.CommitRigInputs();
    CHECK(other.rigCalls == 0);

    // Without another host the three calls are dropped.
    RigHost alone(&mock);
    CHECK(!alone.QuerySensor(3, &result, &confidence));
    alone.EmitEvent(1, EventPhase::Fire, payload, 2);
    alone.MoveCapsule(velocity, 0.25f);
}

void
TestTableAndPin()
{
    MockInputs mock;
    mock.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    mock.Add("/Rig/C.inputs:aim", RigExecHostValueKind::Vec3f);
    mock.Add("/Rig/C.inputs:cell", RigExecHostValueKind::Vec3i);
    const RigTable table = MakeRigTable(mock);
    CHECK(table.inputs.size() == 3 && table.opOutputs.empty());
    CHECK(table.inputs[0].name == "/Rig/C.avars:tx" &&
          table.inputs[0].hostKind == 0);
    CHECK(table.inputs[1].name == "/Rig/C.inputs:aim" &&
          table.inputs[1].hostKind == 7);
    CHECK(table.inputs[2].hostKind == 17);

    const RigPin pin = MakeRigPin(table);
    CHECK(pin.rigexecFormatVersion == rigExec::RigExecFormatVersion);
    CHECK(pin.registryAbiVersion == rigExec::kRigExecRegistryAbiVersion);
    CHECK(pin.tableHash == HashRigTable(table) && pin.tableHash != 0);

    // The pin is the one brainBinary's check takes.
    Program program;
    program.rig = pin;
    std::string error;
    CHECK(CheckRigPin(program, &table, rigExec::RigExecFormatVersion,
                      rigExec::kRigExecRegistryAbiVersion, &error));

    // Another kind or another order is another table.
    MockInputs reordered;
    reordered.Add("/Rig/C.inputs:aim", RigExecHostValueKind::Vec3f);
    reordered.Add("/Rig/C.avars:tx", RigExecHostValueKind::Double);
    reordered.Add("/Rig/C.inputs:cell", RigExecHostValueKind::Vec3i);
    const RigTable other = MakeRigTable(reordered);
    CHECK(HashRigTable(other) != pin.tableHash);
    CHECK(!CheckRigPin(program, &other, rigExec::RigExecFormatVersion,
                       rigExec::kRigExecRegistryAbiVersion, &error));
    CHECK(Contains(error, "recompile"));
}

} // namespace

int
main()
{
    TestEveryKind();
    TestResetAndCommit();
    TestErrors();
    TestForwarding();
    TestTableAndPin();
    return brainRigTest::Finish("testRigHost");
}
