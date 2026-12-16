#ifndef BRAIN_RIG_OPS_OPS_H
#define BRAIN_RIG_OPS_OPS_H

/// The four blend ops as a rigExec op library, name space "brain":
/// ClipPlayer, BlendSpace, AvarMask and Inertialize. USD-free: the ops
/// read and write the registered standard types (std:Double, std:Int,
/// std:DoubleArray), keep their settings as payloads the .rigexec codec
/// can save, and keep per-node state where they need it.
///
/// A host hands BrainRigOpsLibrary() to the registry with the built-in
/// libraries (RigExecRegistryInit, or the `more` argument of
/// RigExecEnsureBuiltinRegistry) before the registry is first used: a
/// process has one registry and it is built once.
///
/// docs/rigexec-additions.md is the specification: ports, settings,
/// state, and what usdRig must add to author and bake these ops.

#include "brainRigOps/kernels.h"

#include "rigExec/api/registry.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace brainRigOps {

inline constexpr uint32_t kNoAvar = 0xffffffffu;

/// A clip: keyed curves for a list of avars, in the op's avar order.
/// Curve i's keys are [curveFirst[i], curveFirst[i + 1]) of times, values
/// and interp (an Interp per key).
struct ClipData {
    double length = 0; // seconds, above 0
    std::vector<uint32_t> curveFirst = {0};
    std::vector<double> times;
    std::vector<double> values;
    std::vector<uint8_t> interp;

    size_t AvarCount() const { return curveFirst.size() - 1; }
    Curve GetCurve(size_t avar) const;
    /// Appends one avar's curve; \p interp empty means Linear throughout.
    void AddCurve(const std::vector<double> &times,
                  const std::vector<double> &values,
                  const std::vector<uint8_t> &interp = {});
    /// False with the reason for a length that is not above 0, offsets
    /// that do not close, key times that do not strictly ascend, a value
    /// that is not finite, or an unknown interpolation.
    bool Validate(std::string *error) const;

    bool operator==(const ClipData &o) const;
};

/// Settings of brain:ClipPlayer.
struct ClipPlayerPayload {
    ClipData clip;
    Loop loop = Loop::Loop;
    /// The avars of the clip that are the root's translation x, y, z, for
    /// the rootDelta output; kNoAvar for a component the clip does not
    /// move.
    uint32_t rootAvars[3] = {kNoAvar, kNoAvar, kNoAvar};

    bool operator==(const ClipPlayerPayload &o) const;
};

/// Settings of brain:BlendSpace: clips of one avar list at points of a
/// one- or two-dimensional parameter space.
struct BlendSpacePayload {
    uint8_t dimensions = 1; // 1 or 2
    /// Seconds of one cycle of the op's time input: time / length is the
    /// normalised phase every sample is read at.
    double length = 1;
    Loop loop = Loop::Loop;
    /// Per sample its point: one value each (ascending) in one dimension,
    /// (x, y) pairs in two.
    std::vector<double> points;
    /// Two dimensions: index triples over the samples.
    std::vector<uint32_t> triangles;
    std::vector<ClipData> samples;

    bool Validate(std::string *error) const;
    bool operator==(const BlendSpacePayload &o) const;
};

// The ops and their ports. Valid after the registry is initialized.
const rigExec::RigExecOpHandle &ClipPlayerOp();
const rigExec::RigExecPortHandle &ClipPlayerTime();      // in  std:Double
const rigExec::RigExecPortHandle &ClipPlayerWeight();    // in  std:Double, optional
const rigExec::RigExecPortHandle &ClipPlayerValues();    // out std:DoubleArray
const rigExec::RigExecPortHandle &ClipPlayerWeightOut(); // out std:Double
const rigExec::RigExecPortHandle &ClipPlayerRootDelta(); // out std:DoubleArray[3]

const rigExec::RigExecOpHandle &BlendSpaceOp();
const rigExec::RigExecPortHandle &BlendSpaceTime();      // in  std:Double
const rigExec::RigExecPortHandle &BlendSpaceWeight();    // in  std:Double, optional
const rigExec::RigExecPortHandle &BlendSpaceParamX();    // in  std:Double
const rigExec::RigExecPortHandle &BlendSpaceParamY();    // in  std:Double, optional
const rigExec::RigExecPortHandle &BlendSpaceValues();    // out std:DoubleArray
const rigExec::RigExecPortHandle &BlendSpaceWeightOut(); // out std:Double
const rigExec::RigExecPortHandle &BlendSpaceSampleWeights(); // out std:DoubleArray

const rigExec::RigExecOpHandle &AvarMaskOp();
const rigExec::RigExecPortHandle &AvarMaskBase();   // in  std:DoubleArray
const rigExec::RigExecPortHandle &AvarMaskLayer();  // in  std:DoubleArray
const rigExec::RigExecPortHandle &AvarMaskMask();   // in  std:DoubleArray, optional
const rigExec::RigExecPortHandle &AvarMaskWeight(); // in  std:Double, optional
const rigExec::RigExecPortHandle &AvarMaskOut();    // out std:DoubleArray

const rigExec::RigExecOpHandle &InertializeOp();
const rigExec::RigExecPortHandle &InertializeIn();        // in  std:DoubleArray
const rigExec::RigExecPortHandle &InertializeTrigger();   // in  std:Int
const rigExec::RigExecPortHandle &InertializeDuration();  // in  std:Double
const rigExec::RigExecPortHandle &InertializeDeltaTime(); // in  std:Double
const rigExec::RigExecPortHandle &InertializeOut();       // out std:DoubleArray

/// The library, for RigExecRegistryInit::opLibraries. It defines no
/// types: its ports use the standard type library's.
const rigExec::RigExecOpLibraryDesc *BrainRigOpsLibrary();

} // namespace brainRigOps

#endif
