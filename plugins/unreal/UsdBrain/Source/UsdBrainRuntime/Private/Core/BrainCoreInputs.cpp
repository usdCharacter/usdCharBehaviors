#include "BrainCoreInputs.h"

#include <algorithm>

namespace UsdBrainCore
{

namespace
{
bool KeyLess(uint32_t ChannelA, uint32_t SourceA, uint32_t ChannelB, uint32_t SourceB)
{
    return ChannelA != ChannelB ? ChannelA < ChannelB : SourceA < SourceB;
}
} // namespace

void FInputLatch::SetHeld(uint32_t Channel, uint32_t Source, const brain_value& Value)
{
    auto It = std::lower_bound(Held.begin(), Held.end(), FEntry{Channel, Source, Value},
        [](const FEntry& A, const FEntry& B) { return KeyLess(A.Channel, A.Source, B.Channel, B.Source); });
    if (It != Held.end() && It->Channel == Channel && It->Source == Source)
    {
        It->Value = Value;
        return;
    }
    Held.insert(It, FEntry{Channel, Source, Value});
}

bool FInputLatch::ClearHeld(uint32_t Channel, uint32_t Source)
{
    for (auto It = Held.begin(); It != Held.end(); ++It)
    {
        if (It->Channel == Channel && It->Source == Source)
        {
            Held.erase(It);
            return true;
        }
    }
    return false;
}

void FInputLatch::ClearAllHeld()
{
    Held.clear();
}

void FInputLatch::QueueOnce(uint32_t Channel, uint32_t Source, const brain_value& Value)
{
    Once.push_back(FEntry{Channel, Source, Value});
}

void FInputLatch::ClearQueued()
{
    Once.clear();
}

uint32_t FInputLatch::Drain(FPushFn Push, void* Context)
{
    uint32_t Accepted = 0;
    for (const FEntry& Entry : Held)
    {
        if (Push(Context, Entry.Channel, Entry.Source, Entry.Value))
        {
            ++Accepted;
        }
    }
    for (const FEntry& Entry : Once)
    {
        if (Push(Context, Entry.Channel, Entry.Source, Entry.Value))
        {
            ++Accepted;
        }
    }
    Once.clear();
    return Accepted;
}

bool FInputLatch::GetHeld(uint32_t Channel, uint32_t Source, brain_value* Out) const
{
    for (const FEntry& Entry : Held)
    {
        if (Entry.Channel == Channel && Entry.Source == Source)
        {
            if (Out)
            {
                *Out = Entry.Value;
            }
            return true;
        }
    }
    return false;
}

} // namespace UsdBrainCore
