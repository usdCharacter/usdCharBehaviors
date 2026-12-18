// The player controller for usdRig's tutorial rolling ball:
// examples/ball/ball_controller.usda compiled against the ball's .rigexec,
// then run in a loop that plays the engine's part. The stick drives capsule
// locomotion; the game pushes the body's velocity back; the brain turns that
// into the ball's heading and roll, and its Spin and Jump tricks into the
// Squash and Move controls.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/rigexecResolver.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cmath>
#include <map>
#include <memory>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

const char kControls[] = "/BallAsset/Rig/Controls/";

// The engine's side: capsule moves become the body's velocity, events are
// counted by output label.
class GameHost : public Host {
public:
    explicit GameHost(const Program *program) : _program(program) {}
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return false; }
    bool ResetRigInput(uint32_t) override { return false; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t output, EventPhase, const Value *, size_t) override
    {
        ++events[_program->outputs[output].label];
    }
    void MoveCapsule(const float v[3], float) override
    {
        moved = true;
        velocity[0] = v[0];
        velocity[1] = v[1];
        velocity[2] = v[2];
    }
    std::map<std::string, int> events;
    bool moved = false;
    float velocity[3] = {0, 0, 0};

private:
    const Program *_program;
};

uint32_t
HostInput(const rigExec::RigExecRuntimeReader &reader, const std::string &control,
          const char *avar)
{
    size_t index = 0;
    const std::string name = std::string(kControls) + control + ".avars:" + avar;
    if (!reader.FindHostInput(name, &index)) {
        std::printf("no host input %s\n", name.c_str());
        return kNone;
    }
    return uint32_t(index);
}

float
Written(const Brain &brain, uint32_t input)
{
    Value v;
    return input != kNone && brain.GetLastRigWrite(input, &v) ? v.f[0] : NAN;
}

uint32_t
StateIndex(const Program &program, const char *label)
{
    for (size_t i = 0; i < program.states.size(); ++i)
        if (program.states[i].label == label)
            return uint32_t(i);
    std::printf("no state %s\n", label);
    return kNone;
}

uint32_t
ChannelIndex(const Program &program, const char *label)
{
    for (size_t i = 0; i < program.channels.size(); ++i)
        if (program.channels[i].label == label)
            return uint32_t(i);
    std::printf("no channel %s\n", label);
    return kNone;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <ball_controller.usda> <tutorial_rolling_ball.rigexec>\n",
                    argv[0]);
        return 2;
    }
    const char *name = "brainLoaderBallController";
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    std::unique_ptr<RigexecResolver> resolver = RigexecResolver::Open(argv[2], &error);
    if (!resolver)
        std::printf("%s\n", error.c_str());
    CHECK(stage && resolver);
    if (!stage || !resolver)
        return loaderTest::Finish(name);

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded =
        LoadBrain(stage, SdfPath("/BallAsset/Brain"), resolver.get(), &desc, &diags, &paths);
    if (!diags.empty())
        loaderTest::Print(diags);
    CHECK(loaded);
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    if (!loaded)
        return loaderTest::Finish(name);

    auto program = std::make_shared<Program>();
    std::vector<LoadDiagnostic> compileDiags;
    const bool compiled = CompileBrain(desc, paths, program.get(), &compileDiags);
    if (!compileDiags.empty())
        loaderTest::Print(compileDiags);
    CHECK(compiled);
    if (!compiled)
        return loaderTest::Finish(name);
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    auto shipped = std::make_shared<Program>();
    CHECK(ReadProgram(bytes.data(), bytes.size(), shipped.get(), &error));
    CHECK(CheckRigPin(*shipped, resolver->GetReader(), &error));
    CHECK(shipped->tickRate == 60);

    std::string fileText;
    CHECK(loaderTest::ReadFile(argv[2], &fileText));
    std::vector<uint8_t> rigBytes(fileText.begin(), fileText.end());
    auto rig = rigExec::RigExecRuntimeReader::Open(
        rigBytes.data(), rigBytes.size(), rigExec::RigExecBuiltinRegistrations(), &error);
    CHECK(rig);
    if (!rig)
        return loaderTest::Finish(name);
    GameHost game(shipped.get());
    RigHost host(rig.get(), &game);
    auto brain = Brain::Create(shipped, &host, shipped->seed, &error);
    if (!brain)
        std::printf("create: %s\n", error.c_str());
    CHECK(brain);
    if (!brain)
        return loaderTest::Finish(name);

    const uint32_t heading = HostInput(*rig, "Move/Squash/Roll", "ry");
    const uint32_t roll = HostInput(*rig, "Move/Squash/Roll/Spin", "rx");
    const uint32_t twirl = HostInput(*rig, "Move/Squash", "ry");
    const uint32_t squashY = HostInput(*rig, "Move/Squash", "sy");
    const uint32_t squashX = HostInput(*rig, "Move/Squash", "sx");
    const uint32_t hop = HostInput(*rig, "Move", "ty");
    const uint32_t idle = StateIndex(*shipped, "Main/Idle");
    const uint32_t rolling = StateIndex(*shipped, "Main/Rolling");
    const uint32_t spinning = StateIndex(*shipped, "Main/Spinning");
    const uint32_t hopping = StateIndex(*shipped, "Main/Hopping");
    const uint32_t move = ChannelIndex(*shipped, "Move");
    const uint32_t velocity = ChannelIndex(*shipped, "Velocity");
    const uint32_t spin = ChannelIndex(*shipped, "Spin");
    const uint32_t jump = ChannelIndex(*shipped, "Jump");
    const uint32_t player = 0, body = 1;
    CHECK(shipped->sources[player].label == "Player");
    CHECK(shipped->sources[body].label == "Body");

    // One engine frame: the stick, the body's velocity from the last capsule
    // move, a tick, the rig.
    float vx = 0, vz = 0;
    auto frame = [&](float sx, float sz) {
        CHECK(brain->PushInput(move, player, Value::Float2(sx, sz)));
        CHECK(brain->PushInput(velocity, body, Value::Float2(vx, vz)));
        game.moved = false;
        brain->Tick();
        if (game.moved) {
            vx = game.velocity[0];
            vz = game.velocity[2];
        } else {
            vx = vz = 0; // inactive locomotion forgets its velocity
        }
        CHECK(rig->Execute(&error));
    };

    for (int i = 0; i < 3; ++i)
        frame(0, 0);
    CHECK_EQ(brain->GetActiveState(0), idle);
    CHECK_EQ(host.GetFailureCount(), 0u);

    // Stick right for a second: the capsule speeds up to maxSpeed 6 at
    // maxAccel 12, the ball heads +X (90 degrees) and rolls.
    for (int i = 0; i < 60; ++i)
        frame(1, 0);
    CHECK_EQ(brain->GetActiveState(0), rolling);
    CHECK(vx > 5.0f && vx <= 6.0f + 1e-4f);
    CHECK(std::fabs(vz) < 1e-4f);
    CHECK(std::fabs(Written(*brain, heading) - 90.0f) < 0.01f);
    const float rolled = Written(*brain, roll);
    CHECK(rolled > 1.0f && rolled < 360.0f);
    CHECK_EQ(host.GetFailureCount(), 0u);
    if (host.GetFailureCount())
        std::printf("rig write: %s\n", host.GetLastError().c_str());

    // Spin: the machine goes Spinning, the ball twirls and squashes, and the
    // stick's grip drops to 0.35 while it lasts.
    CHECK(brain->PushInput(spin, player, Value::Event(true)));
    frame(1, 0);
    frame(1, 0);
    CHECK_EQ(brain->GetActiveState(0), spinning);
    CHECK_EQ(game.events["Spun"], 1);
    // At maxAccel 12 the capsule needs 0.325 s to slow from 6 to 2.1.
    for (int i = 0; i < 18; ++i)
        frame(1, 0);
    const float midTwirl = Written(*brain, twirl);
    CHECK(midTwirl > 0.0f && midTwirl < 720.0f);
    CHECK(Written(*brain, squashY) < 1.0f);
    CHECK(Written(*brain, squashX) > 1.0f);
    CHECK(vx < 6.0f * 0.35f + 0.25f); // slowed by the grip
    for (int i = 0; i < 40; ++i)
        frame(1, 0);
    CHECK(brain->GetActiveState(0) == rolling || brain->GetActiveState(0) == idle);
    // The spin timer resets when the spin ends, so the twirl goes from 720
    // back to 0: two whole turns, the same pose, no visible jump.
    CHECK(std::fabs(Written(*brain, twirl)) < 0.01f);
    CHECK(std::fabs(Written(*brain, squashY) - 1.0f) < 1e-4f);

    // Jump: Hopping, the Move control lifts and comes back down.
    CHECK(brain->PushInput(jump, player, Value::Event(true)));
    float highest = 0;
    bool hopped = false;
    for (int i = 0; i < 45; ++i) {
        frame(0, 0);
        hopped = hopped || brain->GetActiveState(0) == hopping;
        highest = std::max(highest, Written(*brain, hop));
    }
    CHECK(hopped);
    CHECK(highest > 1.4f && highest <= 1.5f + 1e-4f); // 6 * t(1-t) peaks at 1.5
    CHECK_EQ(game.events["Hopped"], 1);
    CHECK_EQ(game.events["Landed"], 1);
    CHECK(std::fabs(Written(*brain, hop)) < 1e-4f);
    for (int i = 0; i < 30; ++i)
        frame(0, 0);
    CHECK_EQ(brain->GetActiveState(0), idle);
    CHECK_EQ(host.GetFailureCount(), 0u);

    return loaderTest::Finish(name);
}
