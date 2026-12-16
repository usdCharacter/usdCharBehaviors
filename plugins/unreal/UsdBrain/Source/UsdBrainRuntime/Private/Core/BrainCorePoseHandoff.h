#pragma once

// The pose handoff between the thread that runs fixed steps (the producer)
// and the thread that reads poses for animation (the consumer).
// Engine-independent, lock-free, single producer and single consumer.
//
// A triple buffer: the producer fills its back buffer and publishes it by
// swapping it with the middle one; the consumer, when the middle one is
// newer than what it holds, swaps its front buffer with the middle one.
// Neither side ever waits or touches the buffer the other side holds, and
// the consumer always sees one whole frame (the last two fixed-step poses
// and their step number), never a mix of two.
//
// In the plugin the producer is UBrainComponent's fixed-step loop and the
// consumer is the component's pose read for its anim nodes, both on the
// game thread today; the handoff keeps the pose consistent if the step
// loop moves to another thread.

#include "BrainCoreMath.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace UsdBrainCore
{

/// The last two fixed-step poses: Previous is the step before Current.
/// Transforms are in the engine's convention, one per rig joint.
struct FPoseFrame
{
    std::vector<Xform> Previous;
    std::vector<Xform> Current;
    /// The step Current belongs to (brain_tick_count after it); 0 for a
    /// buffer never written.
    uint64_t Step = 0;
};

class FPoseHandoff
{
public:
    FPoseHandoff();
    FPoseHandoff(const FPoseHandoff&) = delete;
    FPoseHandoff& operator=(const FPoseHandoff&) = delete;

    /// Sizes all three buffers for JointCount joints and forgets every
    /// frame. Not concurrent with anything else.
    void Configure(uint32_t JointCount);

    /// Producer: the buffer to fill. Stays the producer's until Publish.
    FPoseFrame& BeginWrite();
    /// Producer: makes the filled buffer the newest frame.
    void Publish();

    /// Consumer: the newest published frame, or null before the first
    /// Publish. The frame stays valid and unchanged until the consumer's
    /// next AcquireLatest call.
    const FPoseFrame* AcquireLatest();

    uint32_t GetJointCount() const { return JointCount; }

private:
    static constexpr uint32_t IndexMask = 0x3u;
    static constexpr uint32_t FreshBit = 0x4u;

    FPoseFrame Buffers[3];
    std::atomic<uint32_t> Middle;
    uint32_t Back = 0;  // producer only
    uint32_t Front = 2; // consumer only
    uint32_t JointCount = 0;
};

} // namespace UsdBrainCore
