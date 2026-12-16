// FPoseHandoff under two threads: a producer publishing frames as fast as
// it can and a consumer acquiring them. Every frame the consumer sees must
// be whole (all its values written by the one Publish that made it) and
// the steps it sees must never go backwards. Built with ThreadSanitizer
// when the compiler has it, so a data race fails the run.
#include "BrainCorePoseHandoff.h"

#include <atomic>
#include <cstdio>
#include <thread>

using namespace UsdBrainCore;

int
main()
{
    const uint32_t kJoints = 64;
    const uint64_t kFrames = 200000;
    FPoseHandoff handoff;
    handoff.Configure(kJoints);
    if (handoff.AcquireLatest() != nullptr) {
        std::printf("a frame before any Publish\n");
        return 1;
    }

    std::atomic<bool> done(false);
    std::thread producer([&]() {
        for (uint64_t step = 1; step <= kFrames; ++step) {
            FPoseFrame &frame = handoff.BeginWrite();
            for (uint32_t j = 0; j < kJoints; ++j) {
                frame.Previous[j].Translation[0] = double(step - 1);
                frame.Current[j].Translation[0] = double(step);
                frame.Current[j].Translation[1] = double(j);
            }
            frame.Step = step;
            handoff.Publish();
        }
        done.store(true, std::memory_order_release);
    });

    uint64_t lastStep = 0, seen = 0, torn = 0, backwards = 0;
    for (;;) {
        const bool finished = done.load(std::memory_order_acquire);
        const FPoseFrame *frame = handoff.AcquireLatest();
        if (frame) {
            if (frame->Step < lastStep)
                ++backwards;
            if (frame->Step != lastStep)
                ++seen;
            lastStep = frame->Step;
            for (uint32_t j = 0; j < kJoints; ++j)
                if (frame->Current[j].Translation[0] != double(frame->Step) ||
                    frame->Previous[j].Translation[0] != double(frame->Step - 1) ||
                    frame->Current[j].Translation[1] != double(j))
                    ++torn;
        }
        if (finished && lastStep == kFrames)
            break;
    }
    producer.join();
    std::printf("handoff: %llu distinct frames seen of %llu, %llu torn, %llu backwards\n",
                (unsigned long long)seen, (unsigned long long)kFrames, (unsigned long long)torn,
                (unsigned long long)backwards);
    return torn == 0 && backwards == 0 && lastStep == kFrames ? 0 : 1;
}
