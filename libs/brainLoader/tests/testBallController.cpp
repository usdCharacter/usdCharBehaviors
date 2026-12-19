// The player controller for usdRig's tutorial rolling ball:
// examples/ball/ball_controller.usda compiled against the ball's .rigexec,
// then run in a loop that plays the engine's part. The stick drives capsule
// locomotion; the game pushes the body's velocity back; the brain turns that
// into the ball's orientation (Spin rx, ry, rz), its Spin and Jump
// tricks into the Squash and Move controls, and a wall stopping the body
// into a short squash against the wall.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/rigexecResolver.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <algorithm>
#include <array>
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

/// The rotation of rigExec's XYZ control Euler degrees, Rz Ry Rx, for
/// column vectors.
using Mat3 = std::array<std::array<double, 3>, 3>;

Mat3
EulerMatrix(double rx, double ry, double rz)
{
    const double d = 3.14159265358979323846 / 180.0;
    const double ca = std::cos(rx * d), sa = std::sin(rx * d);
    const double cb = std::cos(ry * d), sb = std::sin(ry * d);
    const double cc = std::cos(rz * d), sc = std::sin(rz * d);
    return {{{cc * cb, cc * sb * sa - sc * ca, cc * sb * ca + sc * sa},
             {sc * cb, sc * sb * sa + cc * ca, sc * sb * ca - cc * sa},
             {-sb, cb * sa, cb * ca}}};
}

/// Degrees between two orientations: the angle of a^T b.
double
TurnBetween(const Mat3 &a, const Mat3 &b)
{
    double trace = 0;
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            trace += a[k][i] * b[k][i];
    const double c = std::max(-1.0, std::min(1.0, (trace - 1) / 2));
    return std::acos(c) * 180.0 / 3.14159265358979323846;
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

    const uint32_t rollX = HostInput(*rig, "Move/Squash/Roll/Spin", "rx");
    const uint32_t rollY = HostInput(*rig, "Move/Squash/Roll/Spin", "ry");
    const uint32_t rollZ = HostInput(*rig, "Move/Squash/Roll/Spin", "rz");
    auto pose = [&] {
        return EulerMatrix(Written(*brain, rollX), Written(*brain, rollY),
                           Written(*brain, rollZ));
    };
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
    bool wallAtX = false; // a collider stops the body moving +X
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
        if (wallAtX)
            vx = std::min(vx, 0.0f); // the engine's slide stops at the wall
        CHECK(rig->Execute(&error));
    };

    for (int i = 0; i < 3; ++i)
        frame(0, 0);
    CHECK_EQ(brain->GetActiveState(0), idle);
    CHECK_EQ(host.GetFailureCount(), 0u);

    // The orientation starts at rest: no rotation at all.
    CHECK(TurnBetween(pose(), EulerMatrix(0, 0, 0)) < 1e-3);

    // Stick right for a second: the capsule speeds up to maxSpeed 6 at
    // maxAccel 12 and the ball rolls about -Z. No tick turns it more than
    // the distance it travels: the first push does not swing it round to a
    // new heading (the old brain yawed it 90 degrees in one tick here).
    double travelled = 0; // radians: distance / radius 1
    Mat3 last = pose();
    double biggestTurn = 0;
    for (int i = 0; i < 60; ++i) {
        travelled += vx / 60.0; // the velocity this frame pushes
        frame(1, 0);
        const Mat3 now = pose();
        biggestTurn = std::max(biggestTurn, TurnBetween(last, now));
        last = now;
    }
    CHECK_EQ(brain->GetActiveState(0), rolling);
    CHECK(vx > 5.0f && vx <= 6.0f + 1e-4f);
    CHECK(std::fabs(vz) < 1e-4f);
    CHECK(biggestTurn < 6.0 * 57.29578 / 60.0 + 0.01);
    // Rolling +X is a turn about -Z by the distance travelled.
    const double degrees = travelled * 57.29578;
    CHECK(degrees > 60.0);
    CHECK(TurnBetween(pose(), EulerMatrix(0, 0, -degrees)) < 0.05);
    CHECK(std::fabs(Written(*brain, rollX)) < 0.01f);
    CHECK(std::fabs(Written(*brain, rollY)) < 0.01f);
    CHECK_EQ(host.GetFailureCount(), 0u);
    if (host.GetFailureCount())
        std::printf("rig write: %s\n", host.GetLastError().c_str());

    // Stick forward now (+Z): the ball keeps the pose it rolled to and
    // only changes the axis it turns about, so no tick jumps.
    for (int i = 0; i < 30; ++i) {
        frame(0, 1);
        const Mat3 now = pose();
        biggestTurn = std::max(biggestTurn, TurnBetween(last, now));
        last = now;
    }
    CHECK(vz > 1.0f);
    CHECK(biggestTurn < 6.0 * 57.29578 / 60.0 + 0.01);
    // Back to full speed +X for the tricks.
    for (int i = 0; i < 60; ++i)
        frame(1, 0);
    CHECK(vx > 5.9f && std::fabs(vz) < 1e-3f);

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
    // Speeding up, braking, spinning and hopping never read as a bump.
    CHECK_EQ(game.events["Bumped"], 0);

    // A wall: roll +X at full speed, then a collider stops the body. The
    // brain sees the velocity it lost, fires Bumped and squashes the ball
    // against the wall for 0.3 s: narrower along X, wider along Z, a
    // little taller, and slid toward the wall by as much as it flattened.
    const uint32_t squashZ = HostInput(*rig, "Move/Squash", "sz");
    const uint32_t pressX = HostInput(*rig, "Move", "tx");
    const uint32_t pressZ = HostInput(*rig, "Move", "tz");
    for (int i = 0; i < 60; ++i)
        frame(1, 0);
    CHECK(vx > 5.9f);
    CHECK(std::fabs(Written(*brain, squashX) - 1.0f) < 1e-4f);
    wallAtX = true;
    float flattest = 1, widest = 1, tallest = 1, pressed = 0;
    bool keptContact = true;
    for (int i = 0; i < 30; ++i) {
        frame(1, 0); // the stick still pushes into the wall
        const float sxNow = Written(*brain, squashX);
        flattest = std::min(flattest, sxNow);
        widest = std::max(widest, Written(*brain, squashZ));
        tallest = std::max(tallest, Written(*brain, squashY));
        const float press = Written(*brain, pressX);
        pressed = std::max(pressed, press);
        // The wall side of the ball, press + radius * sx, stays at 1.
        keptContact = keptContact && std::fabs(press + sxNow - 1.0f) < 1e-3f;
        CHECK(std::fabs(Written(*brain, pressZ)) < 1e-4f);
    }
    CHECK_EQ(game.events["Bumped"], 1);
    // 6 m/s at 4% per m/s caps at 22%.
    CHECK(flattest < 0.80f && flattest >= 0.78f - 1e-3f);
    CHECK(widest > 1.10f && widest <= 1.111f);
    CHECK(tallest > 1.10f && tallest <= 1.111f);
    CHECK(pressed > 0.2f && pressed <= 0.221f);
    CHECK(keptContact);
    // Half a second later the bump is over and the ball is round again.
    CHECK(std::fabs(Written(*brain, squashX) - 1.0f) < 1e-4f);
    CHECK(std::fabs(Written(*brain, pressX)) < 1e-4f);
    // Still pushing into the wall, the collider lets go for one frame (the
    // body moves at the capsule's full speed) and catches it again: that
    // flicker is not a second hit.
    wallAtX = false;
    frame(1, 0);
    CHECK(vx > 5.0f);
    wallAtX = true;
    for (int i = 0; i < 20; ++i)
        frame(1, 0);
    CHECK_EQ(game.events["Bumped"], 1);
    CHECK(std::fabs(Written(*brain, squashX) - 1.0f) < 1e-4f);
    CHECK_EQ(host.GetFailureCount(), 0u);

    return loaderTest::Finish(name);
}
