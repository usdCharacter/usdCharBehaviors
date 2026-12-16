#include "BrainCoreLabels.h"

#include <algorithm>
#include <cstring>

namespace UsdBrainCore
{

uint64_t FLabelIndex::HashLabel(const char* Label)
{
    uint64_t Hash = 0xcbf29ce484222325ull;
    for (const unsigned char* Cursor = reinterpret_cast<const unsigned char*>(Label); *Cursor; ++Cursor)
    {
        Hash ^= *Cursor;
        Hash *= 0x100000001b3ull;
    }
    return Hash;
}

void FLabelIndex::Clear()
{
    Entries.clear();
    Text.clear();
    Count = 0;
}

void FLabelIndex::Build(const char* const* Labels, uint32_t InCount)
{
    Clear();
    Count = InCount;
    for (uint32_t Index = 0; Index < InCount; ++Index)
    {
        const char* Label = Labels ? Labels[Index] : nullptr;
        if (!Label)
        {
            continue;
        }
        FEntry Entry;
        Entry.Hash = HashLabel(Label);
        Entry.Index = Index;
        Entry.Offset = uint32_t(Text.size());
        Text.insert(Text.end(), Label, Label + std::strlen(Label) + 1);
        Entries.push_back(Entry);
    }
    std::sort(Entries.begin(), Entries.end(), [](const FEntry& A, const FEntry& B) {
        return A.Hash != B.Hash ? A.Hash < B.Hash : A.Index < B.Index;
    });
}

uint32_t FLabelIndex::Find(const char* Label) const
{
    if (!Label)
    {
        return None;
    }
    const uint64_t Hash = HashLabel(Label);
    auto It = std::lower_bound(Entries.begin(), Entries.end(), Hash,
        [](const FEntry& Entry, uint64_t Value) { return Entry.Hash < Value; });
    for (; It != Entries.end() && It->Hash == Hash; ++It)
    {
        if (std::strcmp(Text.data() + It->Offset, Label) == 0)
        {
            return It->Index;
        }
    }
    return None;
}

} // namespace UsdBrainCore
