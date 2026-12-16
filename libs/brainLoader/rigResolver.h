#ifndef BRAIN_LOADER_RIG_RESOLVER_H
#define BRAIN_LOADER_RIG_RESOLVER_H

/// How the scene walk turns a rig target on the stage into an index of the
/// rig program: a host input index for what the brain writes, a published
/// op output index for what it taps. USD-bound (it takes SdfPath); nothing
/// here crosses into BrainDesc but the indices, kinds and types.
///
/// Two resolvers ship: TableResolver, over a rig table read from a small
/// JSON file, and RigexecResolver (rigexecResolver.h), over an opened
/// .rigexec. Both resolve by name with the rules of NamedRigResolver. A
/// DCC backs the interface with its live evaluator instead: FindHostInput
/// over the evaluator's RigExecHostInputs, FindOpOutput over the taps it
/// can publish, and the table and pin of the .rigexec it would bake.

#include "brainBinary/program.h"
#include "brainBinary/value.h"

#include <pxr/usd/sdf/path.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace brainLoader {

/// What the brain prim wants the target for. A resolver may use it to
/// pick among the host inputs of one prim.
enum class RigTargetHint : uint8_t {
    Control,        // RigBinding, targetKind control
    IkGoal,         // RigBinding, targetKind ikGoal
    MoverInput,     // RigBinding, targetKind moverInput
    HostInput,      // RigBinding, targetKind hostInput
    LayerInfluence, // LayerDrive brain:layer
    LocomotionRoot, // Locomotion brain:root
    SensorOrigin,   // Sensor brain:origin
};

const char *RigTargetHintName(RigTargetHint hint);

class RigResolver {
public:
    virtual ~RigResolver();

    /// The host input a brain output writes for the composed target
    /// \p primOrProperty. False with the reason in \p why, which should
    /// name what the rig does offer near the target.
    virtual bool FindHostInput(const pxr::SdfPath &primOrProperty,
                               RigTargetHint hint, uint32_t *index,
                               uint8_t *hostKind, std::string *why) = 0;

    /// The published op output behind the tapped \p property, as a value
    /// of type \p wanted (the tap slot's type). On success \p type is
    /// \p wanted. False with the reason in \p why when the rig publishes
    /// no such output or its type cannot become \p wanted; \p index is
    /// then kNone when the output does not exist.
    virtual bool FindOpOutput(const pxr::SdfPath &property,
                              brain::ValueType wanted, uint32_t *index,
                              brain::ValueType *type, std::string *why) = 0;

    /// The tables the indices point into, and the pin a program compiled
    /// against them carries.
    virtual const brain::RigTable &GetRigTable() const = 0;
    virtual brain::RigPin GetRigPin() const = 0;
};

/// Resolves by name against a RigTable, the way a .rigexec names things:
///
///   a property target </Rig/Controls/Hips.avars:tx>
///       the host input named "/Rig/Controls/Hips.avars:tx"
///   a prim target </Rig/Layers/Crouch> with hint LayerInfluence
///       the host input "/Rig/Layers/Crouch.rigExec:influence"
///   any other prim target </Rig/Root_ctrl>
///       the host input named "/Rig/Root_ctrl" (a transform input)
///   a tapped property </Rig/Legs/ContactL.outputs:contact>
///       the op output published as "/Rig/Legs/ContactL.outputs:contact"
///
/// MapPrefix rewrites stage paths before the lookup, for a rig that was
/// baked at another prim path than the one the brain's stage has it at.
class NamedRigResolver : public RigResolver {
public:
    /// Targets at or under \p stagePrefix are looked up at \p rigPrefix.
    /// The longest matching prefix wins.
    void MapPrefix(const pxr::SdfPath &stagePrefix,
                   const pxr::SdfPath &rigPrefix);

    /// The name \p path is looked up under: the mapped path's text.
    std::string GetName(const pxr::SdfPath &path) const;

    bool FindHostInput(const pxr::SdfPath &primOrProperty, RigTargetHint hint,
                       uint32_t *index, uint8_t *hostKind,
                       std::string *why) override;
    bool FindOpOutput(const pxr::SdfPath &property, brain::ValueType wanted,
                      uint32_t *index, brain::ValueType *type,
                      std::string *why) override;
    const brain::RigTable &GetRigTable() const override { return _table; }

protected:
    /// Takes the table; call once, before any lookup.
    void _SetTable(brain::RigTable table);

    /// Whether op output \p index can be read as \p wanted; the reason
    /// in \p why when not.
    virtual bool _CanRead(uint32_t index, brain::ValueType wanted,
                          std::string *why) const = 0;
    /// What a missing op output means for this kind of rig, appended to
    /// the "no such output" reason.
    virtual std::string _MissingOpOutputAdvice() const;

private:
    brain::RigTable _table;
    std::map<std::string, uint32_t> _inputs, _opOutputs;
    std::vector<std::pair<pxr::SdfPath, pxr::SdfPath>> _prefixes;
};

/// A rig table with the brain value types each op output can be read as.
struct RigTableFile {
    brain::RigTable table;
    /// Per op output, the accepted types; never empty.
    std::vector<std::vector<brain::ValueType>> opOutputTypes;
    uint32_t rigexecFormatVersion = 0;
    uint32_t registryAbiVersion = 0;
};

/// Reads the rig table JSON (README.md, "Rig table file"):
///
///   { "rigTable": 1,
///     "rigexecFormatVersion": 77, "registryAbiVersion": 16,
///     "inputs":    [ { "name": "/Rig/Hips.avars:tx", "kind": "double" } ],
///     "opOutputs": [ { "name": "/Rig/Foot.outputs:contact",
///                      "types": ["bool"] } ] }
///
/// "kind" is a host kind name of brainBinary/hostKinds.h; "types" (or a
/// single "type") are brain value type names. The two versions default
/// to 0. False with the reason on anything else.
bool ParseRigTable(const std::string &json, RigTableFile *out,
                   std::string *error);

/// The same format, written with one entry per line and nothing that
/// varies between runs.
std::string WriteRigTable(const RigTableFile &file);

/// Resolves against a rig table file. For tests and for brains authored
/// against a stand-in rig.
class TableResolver : public NamedRigResolver {
public:
    explicit TableResolver(RigTableFile file);

    /// Null with the reason when \p path cannot be read or parsed.
    static std::unique_ptr<TableResolver> Open(const std::string &path,
                                               std::string *error);

    brain::RigPin GetRigPin() const override;

protected:
    bool _CanRead(uint32_t index, brain::ValueType wanted,
                  std::string *why) const override;

private:
    RigTableFile _file;
};

/// Up to \p count of \p candidates closest to \p name: first those that
/// extend it (a property or child of the same prim), then by edit
/// distance. In candidate order within a rank, so the answer is stable.
std::vector<std::string> NearestNames(const std::string &name,
                                      const std::vector<std::string> &candidates,
                                      size_t count);

} // namespace brainLoader

#endif
