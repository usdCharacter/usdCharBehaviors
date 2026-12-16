// Many threads whose first action in a fresh process is to compile a
// brain or to create an instance. The op registry registers its built-in
// ops on first use, so the first use is what is raced here: before the
// threads start, nothing in this program has touched the registry. Each
// thread then runs its own instances, which share only the immutable
// program, and every thread must arrive at the same bytes. The
// thread-sanitizer CI job runs this test to prove there is no data race.
#include "brain_c.h"
#include "exampleBrain.h"

#include "brainBinary/binary.h"
#include "brainCompile/compile.h"
#include "brainRuntime/runtime.h"

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace brain;

namespace {

/// One add op and a slot it counts in, written by hand so that building
/// it looks nothing up in the registry.
Program
Counter()
{
    Program p;
    SlotDef slot;
    slot.label = "count";
    p.slots.push_back(slot);
    p.opNames.push_back("math.add");
    OpDef add;
    add.inputs.resize(2);
    add.inputs[0].kind = RefKind::Slot;
    add.inputs[1].kind = RefKind::Const;
    add.inputs[1].constant = Value::Float(1);
    p.ops.push_back(add);
    p.wires.push_back(ValueType::Float);
    SlotWriteDef write;
    write.source.kind = RefKind::Wire;
    write.slot = 0;
    p.slotWrites.push_back(write);
    return p;
}

} // namespace

int
main()
{
    const int kThreads = 8, kTicks = 200;

    // Shared by every thread, and immutable: the image and its handle
    // (reading and validating a file does not use the registry), and the
    // example's description.
    std::vector<uint8_t> bytes;
    std::string error;
    if (!WriteProgram(Counter(), &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return 2;
    }
    brain_program *shared = brain_load(bytes.data(), bytes.size(), nullptr);
    if (!shared) {
        std::printf("brain_load failed\n");
        return 2;
    }
    const e2e::ExampleBrain example = e2e::BuildExampleBrain();

    std::atomic<bool> go{false};
    std::atomic<int> failures{0};
    std::vector<std::vector<uint8_t>> compiled(kThreads), finalC(kThreads),
        finalCpp(kThreads);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            while (!go.load())
                std::this_thread::yield();
            // First action: half the threads create from the shared
            // program, the other half compile.
            brain_instance *c = nullptr;
            auto program = std::make_shared<Program>();
            if (t % 2 == 0) {
                c = brain_create(shared, nullptr, 1, nullptr);
                if (!Compile(example.desc, program.get(), nullptr))
                    ++failures;
            } else {
                if (!Compile(example.desc, program.get(), nullptr))
                    ++failures;
                c = brain_create(shared, nullptr, 1, nullptr);
            }
            std::string why;
            std::unique_ptr<Brain> cpp = Brain::Create(program, nullptr, &why);
            if (!c || !cpp) {
                ++failures;
                brain_destroy(c);
                return;
            }
            if (!WriteProgram(*program, &compiled[t], nullptr))
                ++failures;
            for (int tick = 1; tick <= kTicks; ++tick) {
                brain_tick(c);
                if (tick % 20 == 5)
                    cpp->PushInput(example.chJump, example.player, Value::Event(true));
                cpp->PushInput(example.chMove, example.player,
                               Value::Float2(float(tick % 3) - 1.0f, 0.5f));
                cpp->FeedTap(example.tapFootL, Value::Bool(tick % 20 > 12));
                cpp->Tick();
                // More instances come and go while the others tick.
                if (tick % 50 == 0) {
                    brain_instance *extra = brain_create(shared, nullptr, 2, nullptr);
                    if (!extra)
                        ++failures;
                    brain_tick(extra);
                    brain_destroy(extra);
                }
            }
            brain_value count;
            if (!brain_get_slot(c, 0, &count) || count.f[0] != float(kTicks))
                ++failures;
            finalC[t].resize(brain_snapshot(c, nullptr, 0));
            brain_snapshot(c, finalC[t].data(), finalC[t].size());
            finalCpp[t].resize(cpp->Snapshot(nullptr, 0));
            cpp->Snapshot(finalCpp[t].data(), finalCpp[t].size());
            brain_destroy(c);
        });
    }
    go.store(true);
    for (std::thread &thread : threads)
        thread.join();
    brain_program_free(shared);

    // Every thread compiled the same file and ran to the same state.
    for (int t = 0; t < kThreads; ++t) {
        if (compiled[t].empty() || compiled[t] != compiled[0])
            ++failures;
        if (finalC[t].empty() || finalC[t] != finalC[0])
            ++failures;
        if (finalCpp[t].empty() || finalCpp[t] != finalCpp[0])
            ++failures;
    }
    if (failures.load()) {
        std::printf("brainE2EThreads: %d check(s) FAILED\n", failures.load());
        return 1;
    }
    std::printf("brainE2EThreads: ok\n");
    return 0;
}
