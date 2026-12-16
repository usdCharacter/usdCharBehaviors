// What the C API guarantees whatever order a host calls it in: a mind
// outlives its handle while a body is linked to it, an exception that
// escapes a tick marks the instance failed instead of vanishing, a
// brain_host announces its own size, and the source, held-control and
// rollback calls agree with the C++ runtime. Run under AddressSanitizer
// this is the use-after-free and leak check of the instance lifetimes.
#include "cRunner.h"
#include "e2eSupport.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"

#include <cstddef>
#include <stdexcept>

using namespace e2e;

namespace {

std::vector<uint8_t>
Image(const Program &program)
{
    std::vector<uint8_t> bytes;
    std::string error;
    if (!WriteProgram(program, &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        std::exit(2);
    }
    return bytes;
}

brain_program *
Load(const Program &program)
{
    const std::vector<uint8_t> bytes = Image(program);
    char *error = nullptr;
    brain_program *loaded = brain_load(bytes.data(), bytes.size(), &error);
    if (!loaded) {
        std::printf("brain_load: %s\n", error ? error : "(no reason)");
        std::exit(2);
    }
    return loaded;
}

/// A brain with one float slot "v". A mind publishes it on Out channel
/// "move" and counts it up by `step` per tick; a body takes In channel
/// "move" (default -1) from an upstream source, and also publishes it,
/// so bodies chain.
Program
Linked(bool mind, float step = 1)
{
    Program p;
    SlotDef slot;
    slot.label = "v";
    slot.initial = Value::Float(0);
    p.slots.push_back(slot);
    ChannelDef channel;
    channel.slot = 0;
    channel.label = "move";
    if (mind) {
        channel.direction = ChannelDirection::Out;
        p.channels.push_back(channel);
        p.opNames.push_back("math.add");
        OpDef add;
        add.inputs.resize(2);
        add.inputs[0].kind = RefKind::Slot;
        add.inputs[0].index = 0;
        add.inputs[1].kind = RefKind::Const;
        add.inputs[1].constant = Value::Float(step);
        p.ops.push_back(add);
        p.wires.push_back(ValueType::Float);
        SlotWriteDef write;
        write.source.kind = RefKind::Wire;
        write.slot = 0;
        p.slotWrites.push_back(write);
    } else {
        channel.defaultValue = Value::Float(-1);
        p.channels.push_back(channel);
        SourceDef source;
        source.upstream = true;
        source.label = "mind";
        p.sources.push_back(source);
        // A second slot republishes what came in, for a body further down.
        slot.label = "out";
        p.slots.push_back(slot);
        SlotWriteDef write;
        write.source.kind = RefKind::Slot;
        write.source.index = 0;
        write.slot = 1;
        p.slotWrites.push_back(write);
        ChannelDef out;
        out.slot = 1;
        out.label = "move";
        out.direction = ChannelDirection::Out;
        p.channels.push_back(out);
    }
    return p;
}

float
SlotOf(const brain_instance *brain, uint32_t slot = 0)
{
    brain_value v;
    return brain_get_slot(brain, slot, &v) ? v.f[0] : -999.0f;
}

/// The reviewer's sequence: the mind's handle is destroyed while a body
/// is still linked, and the body goes on ticking.
void
TestMindDestroyedBeforeItsBody()
{
    brain_program *mindProgram = Load(Linked(true));
    brain_program *bodyProgram = Load(Linked(false));
    brain_instance *mind = brain_create(mindProgram, nullptr, 0, nullptr);
    brain_instance *body = brain_create(bodyProgram, nullptr, 0, nullptr);
    CHECK(mind && body);
    CHECK(brain_set_upstream(body, 0, mind, nullptr));
    for (int tick = 1; tick <= 3; ++tick) {
        brain_tick(mind);
        brain_tick(body);
        CHECK(SlotOf(body) == float(tick));
    }
    // E.g. a garbage-collected wrapper finalised the mind first.
    brain_destroy(mind);
    for (int tick = 0; tick < 200; ++tick) {
        brain_tick(body);
        // The mind is frozen at its last tick, and still readable.
        CHECK(SlotOf(body) == 3.0f);
    }
    // Unlinking lets the mind go; the channel is back on its default.
    CHECK(brain_set_upstream(body, 0, nullptr, nullptr));
    brain_tick(body);
    CHECK(SlotOf(body) == -1.0f);
    brain_destroy(body);

    // The other orders, each with the program handles freed first.
    for (int order = 0; order < 4; ++order) {
        mind = brain_create(mindProgram, nullptr, 0, nullptr);
        body = brain_create(bodyProgram, nullptr, 0, nullptr);
        brain_instance *second = brain_create(bodyProgram, nullptr, 0, nullptr);
        CHECK(mind && body && second);
        if (order == 3) {
            brain_program_free(mindProgram);
            brain_program_free(bodyProgram);
            mindProgram = bodyProgram = nullptr;
        }
        // One mind, two bodies; then a chain mind -> body -> second.
        CHECK(brain_set_upstream(body, 0, mind, nullptr));
        CHECK(brain_set_upstream(second, 0, order % 2 ? body : mind, nullptr));
        brain_tick(mind);
        brain_tick(body);
        brain_tick(second);
        switch (order) {
        case 0: // mind, body, second
            brain_destroy(mind);
            brain_tick(body);
            brain_tick(second);
            brain_destroy(body);
            brain_tick(second);
            brain_destroy(second);
            break;
        case 1: // the middle of the chain first
            brain_destroy(body);
            brain_tick(mind);
            brain_tick(second);
            CHECK(SlotOf(second) == 1.0f); // the frozen body's output
            brain_destroy(mind);
            brain_tick(second);
            brain_destroy(second);
            break;
        case 2: // bodies first: the ordinary order
            brain_destroy(second);
            brain_destroy(body);
            brain_tick(mind);
            brain_destroy(mind);
            break;
        default: // relinking drops the old mind
            brain_destroy(mind);
            CHECK(brain_set_upstream(body, 0, nullptr, nullptr));
            brain_tick(body);
            brain_destroy(second);
            brain_tick(body);
            brain_destroy(body);
            break;
        }
    }
    brain_program_free(mindProgram);
    brain_program_free(bodyProgram);
}

/// Two instances linked to each other, and a ring of three: destroying
/// the handles frees everything (the leak check of the sanitizer build
/// is what looks), in whatever order.
void
TestMutualLinksAreFreed()
{
    brain_program *program = Load(Linked(false));
    for (int order = 0; order < 2; ++order) {
        brain_instance *a = brain_create(program, nullptr, 0, nullptr);
        brain_instance *b = brain_create(program, nullptr, 0, nullptr);
        brain_instance *c = brain_create(program, nullptr, 0, nullptr);
        CHECK(a && b && c);
        CHECK(brain_set_upstream(a, 0, b, nullptr));
        CHECK(brain_set_upstream(b, 0, a, nullptr));
        // A brain cannot be its own mind.
        char *error = nullptr;
        CHECK(!brain_set_upstream(c, 0, c, &error));
        CHECK(error && Contains(error, "its own upstream mind"));
        brain_free_string(error);
        CHECK(brain_set_upstream(c, 0, a, nullptr));
        for (int tick = 0; tick < 5; ++tick) {
            brain_tick(a);
            brain_tick(b);
            brain_tick(c);
        }
        if (order == 0) {
            brain_destroy(a);
            brain_tick(b);
            brain_tick(c);
            brain_destroy(b);
            brain_tick(c);
            brain_destroy(c);
        } else {
            brain_destroy(c);
            brain_destroy(b);
            brain_tick(a);
            brain_destroy(a);
        }
    }
    {
        brain_instance *ring[3];
        for (brain_instance *&brain : ring)
            brain = brain_create(program, nullptr, 0, nullptr);
        for (int k = 0; k < 3; ++k)
            CHECK(brain_set_upstream(ring[k], 0, ring[(k + 1) % 3], nullptr));
        for (brain_instance *brain : ring)
            brain_tick(brain);
        for (brain_instance *brain : ring)
            brain_destroy(brain);
    }
    brain_program_free(program);
}

struct Thrower {
    int throwOnSet = 0; // 1: a std::exception, 2: something else
    int sets = 0, resets = 0, commits = 0;
};

/// A rig binding always on, input 3: every tick sets it.
Program
Writer()
{
    Program p;
    SlotDef slot;
    slot.label = "v";
    p.slots.push_back(slot);
    SourceDef source;
    source.label = "player";
    p.sources.push_back(source);
    ChannelDef channel;
    channel.slot = 0;
    channel.label = "v";
    p.channels.push_back(channel);
    OutputDef binding;
    binding.kind = OutputKind::RigBinding;
    binding.label = "bind";
    binding.source.kind = RefKind::Slot;
    binding.source.index = 0;
    binding.rigInput = 3;
    binding.hostKind = kHostKindDouble;
    p.outputs.push_back(binding);
    return p;
}

std::vector<uint8_t>
SnapshotOf(const brain_instance *brain)
{
    std::vector<uint8_t> bytes(brain_snapshot(brain, nullptr, 0));
    brain_snapshot(brain, bytes.data(), bytes.size());
    return bytes;
}

/// An exception out of a host callback does not leave brain_tick, and
/// does not vanish either: the instance is failed until it is restored.
void
TestFailedInstance()
{
    brain_program *program = Load(Writer());
    Thrower thrower;
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &thrower;
    host.set_rig_input = [](void *ctx, uint32_t, uint8_t, const void *) -> int {
        Thrower *t = static_cast<Thrower *>(ctx);
        if (t->throwOnSet == 1)
            throw std::runtime_error("the engine fell over");
        if (t->throwOnSet == 2)
            throw 42;
        ++t->sets;
        return 1;
    };
    host.commit_rig_inputs = [](void *ctx) { ++static_cast<Thrower *>(ctx)->commits; };
    brain_instance *brain = brain_create(program, &host, 0, nullptr);
    CHECK(brain != nullptr);
    if (!brain)
        return;
    const brain_value one = ToC(Value::Float(1));

    CHECK(!brain_is_failed(brain));
    CHECK(brain_last_error(brain) && brain_last_error(brain)[0] == 0);
    brain_tick(brain);
    brain_tick(brain);
    CHECK(thrower.sets == 2 && thrower.commits == 2 && !brain_is_failed(brain));
    const std::vector<uint8_t> good = SnapshotOf(brain);
    CHECK(!good.empty());

    for (int kind = 1; kind <= 2; ++kind) {
        thrower.throwOnSet = kind;
        brain_tick(brain); // must not throw into this C++ test either
        thrower.throwOnSet = 0;
        CHECK(brain_is_failed(brain) == 1);
        const std::string why = brain_last_error(brain);
        CHECK(Contains(why, "brain_tick threw"));
        CHECK(Contains(why, kind == 1 ? "the engine fell over"
                                      : "an unknown exception"));
        // The step was abandoned before its commit, and nothing runs now.
        const int sets = thrower.sets, commits = thrower.commits;
        const uint64_t count = brain_tick_count(brain);
        CHECK(count == 3);
        brain_tick(brain);
        brain_tick(brain);
        CHECK(brain_tick_count(brain) == count);
        CHECK(thrower.sets == sets && thrower.commits == commits);
        CHECK(!brain_push_input(brain, 0, &one));
        CHECK(!brain_push_input_from(brain, 0, 0, &one));
        CHECK(!brain_push_drag(brain, 3, &one, 1));
        CHECK(!brain_feed_tap(brain, 0, &one));
        CHECK(!brain_set_source_enabled(brain, 0, 0));
        CHECK(brain_snapshot(brain, nullptr, 0) == 0);
        // Reads still answer.
        brain_value v;
        CHECK(brain_get_slot(brain, 0, &v));
        CHECK(brain_get_source_enabled(brain, 0) == 1);
        // A refused restore leaves it failed; a good one clears it.
        std::vector<uint8_t> damaged = good;
        damaged[damaged.size() / 2] ^= 0x10;
        CHECK(!brain_restore(brain, damaged.data(), damaged.size()));
        CHECK(brain_is_failed(brain) == 1);
        CHECK(brain_restore(brain, good.data(), good.size()));
        CHECK(!brain_is_failed(brain) && brain_last_error(brain)[0] == 0);
        CHECK(brain_tick_count(brain) == 2);
        CHECK(brain_push_input(brain, 0, &one));
        brain_tick(brain);
        CHECK(brain_tick_count(brain) == 3 && thrower.sets == sets + 1);
        CHECK(SnapshotOf(brain) != good);
        CHECK(brain_restore(brain, good.data(), good.size()));
    }
    CHECK(brain_is_failed(nullptr) == 0 && brain_last_error(nullptr) == nullptr);
    brain_destroy(brain);
    brain_program_free(program);
}

/// brain_host carries its own size, so a host built against a later
/// header (more callbacks at the end) and this library still agree on
/// where each callback is.
void
TestHostStructSize()
{
    brain_program *program = Load(Writer());
    Thrower counts;
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.ctx = &counts;
    host.set_rig_input = [](void *ctx, uint32_t, uint8_t, const void *) -> int {
        ++static_cast<Thrower *>(ctx)->sets;
        return 1;
    };
    host.commit_rig_inputs = [](void *ctx) { ++static_cast<Thrower *>(ctx)->commits; };

    // The size was never set: refused, with the reason.
    char *error = nullptr;
    CHECK(brain_create(program, &host, 0, &error) == nullptr);
    CHECK(error && Contains(error, "struct_size is 0") &&
          Contains(error, "sizeof(brain_host)"));
    brain_free_string(error);
    // Smaller than the struct of the first API version, which ended with
    // move_capsule: refused.
    const uint32_t firstSize = uint32_t(offsetof(brain_host, drag_released));
    for (uint32_t size : {uint32_t(1), uint32_t(sizeof(void *)),
                          uint32_t(firstSize - 1)}) {
        host.struct_size = size;
        error = nullptr;
        CHECK(brain_create(program, &host, 0, &error) == nullptr);
        CHECK(error && Contains(error, "struct_size"));
        brain_free_string(error);
    }
    CHECK(brain_create(program, &host, 0, nullptr) == nullptr); // error may be NULL

    // Exactly this version's size.
    host.struct_size = sizeof(host);
    brain_instance *brain = brain_create(program, &host, 0, &error);
    CHECK(brain != nullptr && error == nullptr);
    brain_tick(brain);
    CHECK(counts.sets == 1 && counts.commits == 1);
    brain_destroy(brain);

    // A host built against the first header: its struct ends before
    // drag_released, and whatever lies in memory after it is never read
    // as a callback, not even when only part of the pointer is inside
    // struct_size. A drag is held and released; the old callbacks run.
    {
        struct Trap {
            static void BRAIN_C_CALL Released(void *, uint32_t,
                                              const brain_value *, uint8_t)
            {
                std::printf("FAIL: drag_released past struct_size was called\n");
                ++e2e::Failures();
            }
        };
        // The last size: all of drag_released but its final byte.
        const uint32_t dragEnd = uint32_t(offsetof(brain_host, drag_released) +
                                          sizeof(brain_host::drag_released));
        for (uint32_t size : {firstSize, firstSize + 1, dragEnd - 1}) {
            brain_host old = host;
            old.drag_released = Trap::Released;
            old.struct_size = size;
            error = nullptr;
            brain_instance *oldBrain = brain_create(program, &old, 0, &error);
            CHECK(oldBrain != nullptr && error == nullptr);
            const int setsBefore = counts.sets;
            brain_value dragged;
            std::memset(&dragged, 0, sizeof(dragged));
            dragged.type = BRAIN_FLOAT;
            dragged.f[0] = 0.5f;
            CHECK(brain_push_drag(oldBrain, 0, &dragged, 1));
            brain_tick(oldBrain);
            CHECK(brain_push_drag(oldBrain, 0, &dragged, 0));
            brain_tick(oldBrain);
            brain_tick(oldBrain);
            CHECK(counts.sets > setsBefore);
            brain_destroy(oldBrain);
        }
        // With the whole struct the callback is called, once.
        struct Seen {
            static void BRAIN_C_CALL Released(void *ctx, uint32_t input,
                                              const brain_value *value,
                                              uint8_t commit)
            {
                int *seen = static_cast<int *>(ctx);
                if (input == 0 && value && value->type == BRAIN_FLOAT &&
                    value->f[0] == 0.5f && commit == BRAIN_COMMIT_NONE)
                    ++*seen;
            }
        };
        int seen = 0;
        brain_host current;
        std::memset(&current, 0, sizeof(current));
        current.struct_size = sizeof(current);
        current.ctx = &seen;
        current.drag_released = Seen::Released;
        brain_instance *newBrain = brain_create(program, &current, 0, nullptr);
        CHECK(newBrain != nullptr);
        brain_value dragged;
        std::memset(&dragged, 0, sizeof(dragged));
        dragged.type = BRAIN_FLOAT;
        dragged.f[0] = 0.5f;
        CHECK(brain_push_drag(newBrain, 0, &dragged, 1));
        brain_tick(newBrain);
        CHECK(brain_push_drag(newBrain, 0, &dragged, 0));
        brain_tick(newBrain);
        brain_tick(newBrain);
        CHECK(seen == 1);
        brain_destroy(newBrain);
        counts.sets = 1;
        counts.commits = 1;
    }

    // A later header's struct: the known callbacks first, more after.
    // The library takes the part it knows and never reads the rest.
    struct LaterHost {
        brain_host known;
        void (*added)(void *);
        char more[64];
    } later;
    std::memset(&later, 0xee, sizeof(later));
    later.known = host;
    later.known.struct_size = sizeof(later);
    brain = brain_create(program, &later.known, 0, &error);
    CHECK(brain != nullptr);
    brain_tick(brain);
    CHECK(counts.sets == 2 && counts.commits == 2);
    brain_destroy(brain);

    // No host at all is still fine.
    brain = brain_create(program, nullptr, 0, nullptr);
    CHECK(brain != nullptr);
    brain_tick(brain);
    brain_destroy(brain);
    brain_program_free(program);

    // brain_value as bindings lay it out.
    CHECK(sizeof(brain_value) == 24 && offsetof(brain_value, type) == 0);
    CHECK(offsetof(brain_value, i) == 4 && offsetof(brain_value, f) == 8);
    CHECK(BRAIN_PHASE_FIRE == 0 && BRAIN_PHASE_OPEN == 1 && BRAIN_PHASE_CLOSE == 2);
}

/// Sources, held controls and the rollback queue through the C API,
/// against the C++ runtime on the same program.
void
TestSourcesHeldAndResets()
{
    Program p = Writer();
    SourceDef off;
    off.label = "off";
    off.priority = 5;
    off.enabled = false;
    p.sources.push_back(off);
    // The binding is on only in the second state.
    MachineDef machine;
    machine.label = "m";
    machine.initialState = 0;
    machine.states = {0, 1};
    p.machines.push_back(machine);
    p.entryMachine = 0;
    StateDef idle, active;
    idle.machine = active.machine = 0;
    idle.label = "idle";
    active.label = "active";
    active.onUpdate = {0};
    idle.transitions = {0};
    p.states = {idle, active};
    p.outputs[0].always = false;
    SlotDef go;
    go.type = ValueType::Bool;
    go.initial = Value::Bool(false);
    go.label = "go";
    p.slots.push_back(go);
    ChannelDef goChannel;
    goChannel.type = ValueType::Bool;
    goChannel.defaultValue = Value::Bool(false);
    goChannel.slot = 1;
    goChannel.label = "go";
    p.channels.push_back(goChannel);
    TransitionDef t;
    t.to = 1;
    t.guard.kind = RefKind::Slot;
    t.guard.index = 1;
    t.label = "go";
    p.transitions.push_back(t);

    const auto shared = std::make_shared<const Program>(p);
    brain_program *program = Load(p);
    HostLog log;
    log.Bind(p);
    const brain_host host = cHost::Make(&log);
    brain_instance *c = brain_create(program, &host, 0, nullptr);
    std::string why;
    std::unique_ptr<Brain> cpp = Brain::Create(shared, nullptr, &why);
    CHECK(c && cpp);
    if (!c || !cpp)
        return;
    const brain_value three = ToC(Value::Float(3));
    const brain_value yes = ToC(Value::Bool(true));

    // Sources.
    CHECK(brain_get_source_enabled(c, 0) == 1 && brain_get_source_enabled(c, 1) == 0);
    CHECK(brain_get_source_enabled(c, 9) == 0 && brain_get_source_enabled(nullptr, 0) == 0);
    CHECK(!brain_set_source_enabled(c, 9, 1) && !brain_set_source_enabled(nullptr, 0, 1));
    CHECK(!brain_push_input_from(c, 0, 1, &three));
    CHECK(brain_set_source_enabled(c, 1, 1) && cpp->SetSourceEnabled(1, true));
    CHECK(brain_push_input_from(c, 0, 1, &three) && cpp->PushInput(0, 1, Value::Float(3)));
    brain_tick(c);
    cpp->Tick();
    CHECK(SlotOf(c) == 3.0f);
    CHECK(brain_set_source_enabled(c, 1, 0) && cpp->SetSourceEnabled(1, false));
    CHECK(!brain_push_input_from(c, 0, 1, &three));
    CHECK(SnapshotOf(c).size() == cpp->Snapshot(nullptr, 0));
    {
        std::vector<uint8_t> bytes(cpp->Snapshot(nullptr, 0));
        cpp->Snapshot(bytes.data(), bytes.size());
        CHECK(SnapshotOf(c) == bytes);
    }

    // Held controls.
    uint32_t inputs[4] = {77, 77, 77, 77};
    CHECK(brain_held_rig_inputs(c, inputs, 4) == 0 && inputs[0] == 77);
    CHECK(brain_held_rig_inputs(nullptr, inputs, 4) == 0);
    CHECK(brain_push_drag(c, 3, &three, 1));
    CHECK(brain_push_drag(c, 11, &three, 1));
    brain_tick(c);
    CHECK(brain_held_rig_inputs(c, inputs, 4) == 2 && inputs[0] == 3 && inputs[1] == 11);
    inputs[0] = inputs[1] = 77;
    CHECK(brain_held_rig_inputs(c, inputs, 1) == 2 && inputs[0] == 3 && inputs[1] == 77);
    CHECK(brain_held_rig_inputs(c, nullptr, 0) == 2);
    CHECK(brain_held_rig_inputs(c, nullptr, 9) == 2); // NULL is never written
    CHECK(brain_push_drag(c, 3, nullptr, 0) && brain_push_drag(c, 11, nullptr, 0));
    brain_tick(c);
    CHECK(brain_held_rig_inputs(c, inputs, 4) == 0);
    CHECK(log.RigState().empty()); // both drags are over and handed back

    // The rollback queue. A mispredicted `go` sets input 3; the restore
    // queues it and the next tick resets it.
    const std::vector<uint8_t> before = SnapshotOf(c);
    CHECK(brain_pending_rig_resets(c, inputs, 4) == 0);
    CHECK(brain_push_input(c, 1, &yes));
    brain_tick(c);
    brain_tick(c);
    CHECK(!log.RigState().empty());
    CHECK(brain_restore(c, before.data(), before.size()));
    inputs[0] = inputs[1] = 77;
    CHECK(brain_pending_rig_resets(c, inputs, 4) == 1 && inputs[0] == 3 && inputs[1] == 77);
    inputs[0] = 77;
    CHECK(brain_pending_rig_resets(c, inputs, 0) == 1 && inputs[0] == 77);
    CHECK(brain_pending_rig_resets(c, nullptr, 0) == 1);
    CHECK(brain_pending_rig_resets(nullptr, inputs, 4) == 0);
    log.lines.clear();
    brain_tick(c);
    CHECK(log.lines == (std::vector<std::string>{"reset 3", "commit"}));
    CHECK(log.RigState().empty());
    CHECK(brain_pending_rig_resets(c, inputs, 4) == 0);

    brain_destroy(c);
    brain_program_free(program);
}

} // namespace

int
main()
{
    TestMindDestroyedBeforeItsBody();
    TestMutualLinksAreFreed();
    TestFailedInstance();
    TestHostStructSize();
    TestSourcesHeldAndResets();
    return Finish("brainE2ECApiSafety");
}
