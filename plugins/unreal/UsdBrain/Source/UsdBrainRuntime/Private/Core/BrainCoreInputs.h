#pragma once

// What the channel adapter pushes at each fixed step. Engine-independent.
//
// The brain takes a push only for the next tick: a held input (a stick, an
// AI's desired speed) has to be pushed on every step, and an event exactly
// once. Engine input arrives per frame, which may run zero or several steps,
// so the adapter latches it here and drains the latch once per step:
//
//   held   (channel, source) -> value, pushed on every step until cleared;
//   once   values pushed on the next step only, in the order queued.
//
// Held values drain in ascending (channel, source) order, so the order of
// pushes inside a step never depends on the order the game set them in.

#include "brain_c.h"

#include <cstdint>
#include <vector>

namespace UsdBrainCore
{

class FInputLatch
{
public:
    /// Push callback: channel, source, value. Returns the C API's result.
    using FPushFn = int (*)(void* Context, uint32_t Channel, uint32_t Source, const brain_value& Value);

    /// Sets (or replaces) the held value of (Channel, Source).
    void SetHeld(uint32_t Channel, uint32_t Source, const brain_value& Value);
    /// Stops pushing (Channel, Source). False when it was not held.
    bool ClearHeld(uint32_t Channel, uint32_t Source);
    void ClearAllHeld();
    /// Queues one push for the next step.
    void QueueOnce(uint32_t Channel, uint32_t Source, const brain_value& Value);
    void ClearQueued();

    /// Pushes every held value, then every queued one, and empties the
    /// queue. Returns how many pushes the callback accepted (returned
    /// non-zero).
    uint32_t Drain(FPushFn Push, void* Context);

    uint32_t NumHeld() const { return uint32_t(Held.size()); }
    uint32_t NumQueued() const { return uint32_t(Once.size()); }
    /// The held value of (Channel, Source); false when none.
    bool GetHeld(uint32_t Channel, uint32_t Source, brain_value* Out) const;

private:
    struct FEntry
    {
        uint32_t Channel;
        uint32_t Source;
        brain_value Value;
    };
    std::vector<FEntry> Held; // sorted by (Channel, Source)
    std::vector<FEntry> Once;
};

} // namespace UsdBrainCore
