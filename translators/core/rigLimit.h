#ifndef USDBRAIN_TRANSLATORS_CORE_RIG_LIMIT_H
#define USDBRAIN_TRANSLATORS_CORE_RIG_LIMIT_H

/// "The rig is the limit": a translated brain can only drive what the
/// engine can evaluate. Every RigBinding and LayerDrive target is checked
/// against a per-engine capability table: a row says that outputs of one
/// kind, with one target kind and one of some host kinds, map to an engine
/// object (a Control Rig control, an Animation Rigging constraint, a
/// SkeletonModifier3D, an animation layer, baked clips). Without real
/// rig-op information from the engines, the tables are policy, kept small
/// and explicit: they decide on what the rig table says about the target
/// (its host kind) and what the brain says (its target kind), and an
/// engine hint can settle a target the table does not cover:
///
///   brain:<engine>:rigTarget = "<engine object name>"  maps the target
///   brain:<engine>:bake = "true"                       bakes it to clips
///
/// A target that maps to nothing makes the report name the rig input (and
/// so the op behind it) and say that this character uses the run path.

#include "brainBinary/program.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace brainXlate {

struct RigCapabilityRow {
    brain::OutputKind kind = brain::OutputKind::RigBinding;
    /// RigBinding only; ignored for a LayerDrive.
    brain::TargetKind targetKind = brain::TargetKind::Control;
    /// Bit (1 << hostKind) for every host kind the row accepts.
    uint32_t hostKinds = 0;
    /// What the target becomes, e.g. "SkeletonModifier3D (BoneAttachment)".
    const char *engineObject = "";
};

struct RigCapabilityTable {
    const char *engine = "";
    /// The hint namespace of the engine's API schema, brain:<hints>:...
    /// ("omni" for the Omniverse target, else the engine name).
    const char *hints = "";
    std::vector<RigCapabilityRow> rows;
};

/// The tables of the four targets. Each is policy, documented in the
/// translators README.
const RigCapabilityTable &GodotRigCapabilities();
const RigCapabilityTable &UnityRigCapabilities();
const RigCapabilityTable &UnrealRigCapabilities();
const RigCapabilityTable &OmniRigCapabilities();

/// Decides one target. \p hints are the element's hints
/// ("<engine>:rigTarget", "<engine>:bake"). True when it maps, with the
/// engine object in \p object; false with the reason in \p why.
bool CheckRigTarget(const RigCapabilityTable &table, brain::OutputKind kind,
                    brain::TargetKind targetKind, uint8_t hostKind,
                    const std::map<std::string, std::string> &hints,
                    std::string *object, std::string *why);

} // namespace brainXlate

#endif
