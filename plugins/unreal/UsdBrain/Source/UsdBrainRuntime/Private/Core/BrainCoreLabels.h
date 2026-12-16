#pragma once

// Label to index lookup, built once at bind time. Engine-independent.
//
// brain_c's brain_program_find_* walk the table on every call; the plugin
// resolves names (from Blueprints, input mappings, StateTree tasks) through
// this index instead, which hashes once per lookup and gives, like the C
// API, the first index of a label several entries share.

#include <cstdint>
#include <vector>

namespace UsdBrainCore
{

class FLabelIndex
{
public:
    static constexpr uint32_t None = 0xffffffffu;

    /// Labels[i] is entry i's label; a null label is never found. The
    /// strings are copied.
    void Build(const char* const* Labels, uint32_t Count);
    void Clear();

    /// The first index with this label, or None (also for a null label).
    uint32_t Find(const char* Label) const;
    uint32_t Num() const { return Count; }

private:
    struct FEntry
    {
        uint64_t Hash;
        uint32_t Index;
        uint32_t Offset; // into Text
    };
    static uint64_t HashLabel(const char* Label);

    std::vector<FEntry> Entries; // sorted by (Hash, Index)
    std::vector<char> Text;
    uint32_t Count = 0;
};

} // namespace UsdBrainCore
