#include "BrainCorePoseHandoff.h"

namespace UsdBrainCore
{

FPoseHandoff::FPoseHandoff()
    : Middle(1u)
{
}

void FPoseHandoff::Configure(uint32_t InJointCount)
{
    JointCount = InJointCount;
    for (FPoseFrame& Frame : Buffers)
    {
        Frame.Previous.assign(InJointCount, XformIdentity());
        Frame.Current.assign(InJointCount, XformIdentity());
        Frame.Step = 0;
    }
    Back = 0;
    Front = 2;
    Middle.store(1u, std::memory_order_release);
}

FPoseFrame& FPoseHandoff::BeginWrite()
{
    return Buffers[Back];
}

void FPoseHandoff::Publish()
{
    // Release: the consumer that sees the fresh bit sees the frame's bytes.
    const uint32_t Old = Middle.exchange(Back | FreshBit, std::memory_order_acq_rel);
    Back = Old & IndexMask;
}

const FPoseFrame* FPoseHandoff::AcquireLatest()
{
    if (Middle.load(std::memory_order_acquire) & FreshBit)
    {
        // Acquire: the published frame's writes happen before this read.
        const uint32_t Old = Middle.exchange(Front, std::memory_order_acq_rel);
        Front = Old & IndexMask;
    }
    const FPoseFrame& Frame = Buffers[Front];
    return Frame.Step ? &Frame : nullptr;
}

} // namespace UsdBrainCore
