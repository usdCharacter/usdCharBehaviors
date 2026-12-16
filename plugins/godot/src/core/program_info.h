#ifndef USDBRAIN_GODOT_CORE_PROGRAM_INFO_H
#define USDBRAIN_GODOT_CORE_PROGRAM_INFO_H

/// A loaded .brainexec and its tables, read once through the brain_program_*
/// lookups. Everything the plugin resolves by name is resolved here, at
/// bind time; the fixed step only ever uses indices. No Godot header.

#include "brain_c.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace usdbrain {

/// An immutable program: the brain_program handle and copies of its
/// labels. Shared by every character made from it (brain_program is
/// immutable and may be read from any thread).
class ProgramInfo {
private:
    /// Passkey: only the factory can name it, so only Create constructs.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// Use Load.
    explicit ProgramInfo(_FactoryTag) {}

    struct Channel {
        std::string label;
        uint8_t type = 0xff; // brain_value_type
        bool out = false;
    };
    struct Tap {
        std::string label;
        uint32_t rigOutput = BRAIN_NONE;
        uint32_t slot = BRAIN_NONE;
        uint8_t type = 0xff;
    };
    struct Output {
        std::string label;
        uint8_t kind = 0xff; // brain_output_kind
        /// brain_program_output_clip_length; 0 when the header predates it.
        double clipLength = 0;
    };
    struct Sensor {
        std::string label;
        uint8_t kind = 0xff; // 0 sight, 1 hearing, 2 nav query, 3 raycast, 4 proximity
        float range = 0;
        float fov = 0;
        uint32_t originInput = BRAIN_NONE;
        uint8_t resultType = 0xff;
        uint32_t periodTicks = 0;
        std::vector<std::string> filterTags;
    };
    struct Slot {
        std::string label;
        uint8_t type = 0xff;
    };

    /// brain_load of \p bytes. Null with brain_load's message in \p error.
    static std::shared_ptr<const ProgramInfo>
    Load(const uint8_t *bytes, size_t size, std::string *error);

    ~ProgramInfo();
    ProgramInfo(const ProgramInfo &) = delete;
    ProgramInfo &operator=(const ProgramInfo &) = delete;

    const brain_program *Get() const { return _program; }

    double GetTickRate() const { return _tickRate; }
    uint64_t GetSeed() const { return _seed; }
    uint64_t GetRigHash() const { return _rigHash; }
    uint32_t GetRigexecFormat() const { return _rigexecFormat; }
    uint32_t GetRegistryAbi() const { return _registryAbi; }
    /// True when the program was compiled against no rig.
    bool IsRigless() const { return _rigHash == 0; }

    const std::vector<Channel> &GetChannels() const { return _channels; }
    const std::vector<std::string> &GetSources() const { return _sources; }
    const std::vector<Tap> &GetTaps() const { return _taps; }
    const std::vector<Output> &GetOutputs() const { return _outputs; }
    const std::vector<Sensor> &GetSensors() const { return _sensors; }
    const std::vector<Slot> &GetSlots() const { return _slots; }
    const std::vector<std::string> &GetMachines() const { return _machines; }
    const std::vector<std::string> &GetStates() const { return _states; }
    /// The indices of the outputs of kind BRAIN_OUTPUT_EVENT, ascending.
    const std::vector<uint32_t> &GetEventOutputs() const { return _events; }

    /// Index by label, BRAIN_NONE for none; the first of several.
    uint32_t FindChannel(const std::string &label) const;
    uint32_t FindSource(const std::string &label) const;
    uint32_t FindSlot(const std::string &label) const;
    uint32_t FindOutput(const std::string &label) const;
    uint32_t FindTap(const std::string &label) const;
    uint32_t FindSensor(const std::string &label) const;
    uint32_t FindMachine(const std::string &label) const;

    /// brain_program_check_rig: true when the program may run against a
    /// rig with these tables and versions; false with the C API's
    /// message.
    bool CheckRig(uint64_t rigHash, uint32_t rigexecFormat,
                  uint32_t registryAbi, std::string *error) const;

private:
    brain_program *_program = nullptr;
    double _tickRate = 0;
    uint64_t _seed = 0;
    uint64_t _rigHash = 0;
    uint32_t _rigexecFormat = 0;
    uint32_t _registryAbi = 0;
    std::vector<Channel> _channels;
    std::vector<std::string> _sources;
    std::vector<Tap> _taps;
    std::vector<Output> _outputs;
    std::vector<Sensor> _sensors;
    std::vector<Slot> _slots;
    std::vector<std::string> _machines;
    std::vector<std::string> _states;
    std::vector<uint32_t> _events;
};

/// Takes a char * the C API allocated, frees it, and returns its text
/// (or \p fallback for NULL).
std::string TakeCString(char *text, const char *fallback = "unknown reason");

} // namespace usdbrain

#endif
