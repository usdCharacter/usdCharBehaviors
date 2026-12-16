#include "brainLoader/rigexecResolver.h"

#include "brainRig/rigBinding.h"

#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <fstream>
#include <iterator>

namespace brainLoader {

RigexecResolver::RigexecResolver(const rigExec::RigExecRuntimeReader *reader)
    : _reader(reader)
{
    _SetTable(brain::MakeRigTable(*reader));
}

RigexecResolver::~RigexecResolver() = default;

std::unique_ptr<RigexecResolver>
RigexecResolver::Open(const std::string &path, std::string *error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        if (error)
            *error = "cannot open " + path;
        return nullptr;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)),
                               std::istreambuf_iterator<char>());
    std::string why;
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        rigExec::RigExecRuntimeReader::Open(
            bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(),
            &why);
    if (!reader) {
        if (error)
            *error = path + ": " + why;
        return nullptr;
    }
    auto resolver = std::make_unique<RigexecResolver>(reader.get());
    resolver->_owned = std::move(reader);
    // The reader may point into the image it was opened from.
    resolver->_bytes = std::move(bytes);
    return resolver;
}

brain::RigPin
RigexecResolver::GetRigPin() const
{
    return brain::MakeRigPin(GetRigTable());
}

bool
RigexecResolver::_CanRead(uint32_t index, brain::ValueType wanted,
                          std::string *why) const
{
    // brainRig's TapReader owns the table of which rig types become which
    // brain types; ask it with a one-tap program rather than repeat it.
    brain::Program probe;
    brain::SlotDef slot;
    slot.type = wanted;
    slot.initial = brain::Value::Zero(wanted);
    probe.slots.push_back(slot);
    brain::TapDef tap;
    tap.rigOpOutput = index;
    tap.slot = 0;
    tap.label = "probe";
    probe.taps.push_back(tap);
    std::string reason;
    if (brain::TapReader::Create(probe, *_reader, &reason))
        return true;
    if (why)
        *why = reason;
    return false;
}

std::string
RigexecResolver::_MissingOpOutputAdvice() const
{
    return ". A .rigexec publishes only the op outputs its bake was told to "
           "publish, and no usdRig bake publishes a brain's taps yet (the "
           "design spec's open item \"Taps in the bake\"): the bake must "
           "publish this output under the tapped property's path before a "
           "TapBinding can compile against the file";
}

RigTableFile
RigexecResolver::MakeRigTableFile() const
{
    RigTableFile file;
    file.table = GetRigTable();
    const brain::RigPin pin = GetRigPin();
    file.rigexecFormatVersion = pin.rigexecFormatVersion;
    file.registryAbiVersion = pin.registryAbiVersion;
    for (size_t i = 0; i < file.table.opOutputs.size(); ++i) {
        std::vector<brain::ValueType> types;
        for (uint8_t t = 0; t < uint8_t(brain::ValueType::Event); ++t)
            if (_CanRead(uint32_t(i), brain::ValueType(t), nullptr))
                types.push_back(brain::ValueType(t));
        file.opOutputTypes.push_back(std::move(types));
    }
    return file;
}

} // namespace brainLoader
