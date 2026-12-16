#ifndef BRAIN_RIG_JOINT_ANGLES_H
#define BRAIN_RIG_JOINT_ANGLES_H

/// The robot path's read side: the joint target angles a HardwareBridge
/// lists, taken from a rig after it evaluated, for brainRobot's
/// JointLoop::PublishTargets. Not part of the brain's tick: a host calls
/// Read once per brain tick, after the rig's Execute.
///
/// A bridge joint (BridgeJointDef) names one of three sources:
///  - PoseMatrix: rig joint `index` of the reader's joint pose matrices
///    (RigExecRuntimeReader::GetJointPoseMatrices, in path order), read
///    as a hinge about `axis` relative to joint `parent` and to the rest
///    pose (HingeAngle below);
///  - OpOutput: published op output `index`, a std:Double or std:Float in
///    radians;
///  - RigInput: the Float the brain last wrote to host input `index`,
///    which the caller supplies (Brain::GetLastRigWrite), radians.

#include "brainBinary/program.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rigExec {
class RigExecRuntimeReader;
}

namespace brain {

/// The angle, in radians in (-pi, pi], by which a joint is turned about
/// \p axis away from its rest pose, measured in its parent.
///
/// Matrices are 16 doubles, row-major, in the row-vector convention the
/// rig's pose matrices use (a point p of the joint is p * M in asset
/// space; translation in elements 12 to 14). \p joint and \p jointRest
/// are the joint's posed and rest matrices in asset space, \p parent and
/// \p parentRest its parent's; both parents null means the joint is
/// measured in asset space. \p axis is in the joint's rest frame and need
/// not be unit length.
///
/// What is assumed, and what happens otherwise:
///  - The matrices are rigid up to scale. Their upper 3x3 rows are made
///    orthonormal first (Gram-Schmidt in row order), so uniform scale
///    anywhere and scale along a matrix's own axes drop out. Shear is not
///    undone, and a non-uniform scale on an ancestor shears the joints
///    under it.
///  - The joint is a hinge. The local rotation is Q = L * inverse(R),
///    with L = joint * inverse(parent) and R the same of the rest
///    matrices; the angle returned is the twist of Q about the axis (of
///    its swing-twist split), so a rotation component about another axis
///    is ignored, not reported.
///  - Translation is not looked at: a prismatic joint reads as 0.
/// A degenerate input (a zero axis, a matrix with a zero row or a
/// non-finite entry) gives NaN, never 0: Read and ReadMatrices then fail,
/// so the host publishes no target and the JointLoop's watchdog, not a
/// drive to angle 0, deals with a rig that stopped posing the joint.
double HingeAngle(const double joint[16], const double *parent,
                  const double jointRest[16], const double *parentRest,
                  const float axis[3]);

/// The joints of one bridge, bound to a reader's tables.
class JointAngleReader {
public:
    /// The value the brain last wrote to rig host input \p rigInput, in
    /// radians; false when it holds none.
    using RigInputFn = bool (*)(void *ctx, uint32_t rigInput, double *value);

    ~JointAngleReader();
    JointAngleReader(const JointAngleReader &) = delete;
    JointAngleReader &operator=(const JointAngleReader &) = delete;

    /// Binds bridge \p bridge of \p program to \p reader, once. Null with
    /// the reason when the bridge index is out of range; when a
    /// PoseMatrix joint or its parent indexes no joint of the reader, or
    /// the joint there has another path than the program recorded
    /// (BridgeJointDef::rigJoint, when not empty): recompile against this
    /// rig; or when an OpOutput joint indexes no published op output or
    /// one that is not a std:Double or std:Float.
    static std::unique_ptr<JointAngleReader>
    Create(const Program &program, uint32_t bridge,
           const rigExec::RigExecRuntimeReader &reader, std::string *error);

    size_t GetJointCount() const;

    /// The bridge's joint angles after \p reader's last Execute, in
    /// hardware order. False, with \p angles untouched, when \p count is
    /// not the joint count, the reader's last Execute failed (it then
    /// publishes no poses), an op output holds no value, or a RigInput
    /// joint has no value (\p rigInput null, or it returned false). A
    /// false return is "no target this tick": publish nothing and let the
    /// joint loop's watchdog judge.
    ///
    /// The reader hands out its joint matrices as fresh vectors, so this
    /// call allocates when the bridge has PoseMatrix joints; it runs at
    /// the brain's rate, outside Brain::Tick and outside JointLoop::Step.
    bool Read(const rigExec::RigExecRuntimeReader &reader, RigInputFn rigInput,
              void *ctx, double *angles, size_t count);

    /// Read over joint matrices the caller already copied out of
    /// \p reader after its last Execute: \p poses and \p rests hold 16
    /// doubles per joint (the reader's float matrices widened, row-major,
    /// in its joint order), \p jointCount joints each; they may be null
    /// when the bridge has no PoseMatrix joint. Allocates nothing (an
    /// OpOutput joint reads through a scratch reserved at Create), so a
    /// host that keeps the matrices anyway (brain_rig_c does) reads the
    /// angles without the allocation Read makes. The same angles as Read,
    /// bit for bit, for the same matrices.
    bool ReadMatrices(const rigExec::RigExecRuntimeReader &reader,
                      const double *poses, const double *rests,
                      size_t jointCount, RigInputFn rigInput, void *ctx,
                      double *angles, size_t count);

private:
    /// Create's key to the constructor: nothing else can make one.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// For Create, which reaches it through std::make_unique.
    explicit JointAngleReader(_FactoryTag);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace brain

#endif
