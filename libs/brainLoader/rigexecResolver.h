#ifndef BRAIN_LOADER_RIGEXEC_RESOLVER_H
#define BRAIN_LOADER_RIGEXEC_RESOLVER_H

/// Resolves rig targets against a baked .rigexec, the file an engine
/// ships beside the .brainexec. Built only when rigExec was found
/// (BRAINLOADER_HAS_RIGEXEC is then defined for users of brainLoader).
///
/// Host inputs are found by the names the bake gives them: an attribute's
/// path ("/Rig/Controls/Hips.avars:tx"), and for a control or joint prim
/// its "<prim>.posed:space" transform. Op outputs are found by the name
/// they were published under: the tapped property's path, or
/// "<prim>.<port>" for a stage property outputs:<port>, which is how a
/// bake asked by rigExec:bake:opOutputs (a proposed usdRig patch) names
/// them. Upstream usdRig publishes none, and a TapBinding against such a
/// file fails here with that reason. Joints are the reader's joint pose
/// matrices, in their order.

#include "brainLoader/rigResolver.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rigExec {
class RigExecRuntimeReader;
}

namespace brainLoader {

class RigexecResolver : public NamedRigResolver {
public:
    /// Over \p reader, which is borrowed and must outlive the resolver.
    explicit RigexecResolver(const rigExec::RigExecRuntimeReader *reader);
    ~RigexecResolver() override;

    /// Opens \p path with rigExec's built-in op libraries and owns the
    /// reader. Null with the reason when the file cannot be read or the
    /// reader refuses it (another .rigexec format version, for one).
    static std::unique_ptr<RigexecResolver> Open(const std::string &path,
                                                 std::string *error);

    const rigExec::RigExecRuntimeReader &GetReader() const { return *_reader; }

    /// This build's .rigexec format and registry ABI versions with the
    /// hash of the reader's tables (brainRig's MakeRigPin).
    brain::RigPin GetRigPin() const override;

    /// The reader's tables as a rig table file: every host input, and
    /// every published op output with the brain types it can be read as.
    RigTableFile MakeRigTableFile() const;

protected:
    bool _CanRead(uint32_t index, brain::ValueType wanted,
                  std::string *why) const override;
    std::string _MissingOpOutputAdvice() const override;

private:
    const rigExec::RigExecRuntimeReader *_reader = nullptr;
    std::unique_ptr<rigExec::RigExecRuntimeReader> _owned;
    std::vector<uint8_t> _bytes;
};

} // namespace brainLoader

#endif
