#ifndef USDBRAIN_GODOT_BRAIN_POSE_MODIFIER_H
#define USDBRAIN_GODOT_BRAIN_POSE_MODIFIER_H

/// BrainPoseModifier3D: the pose bridge. A SkeletonModifier3D, so it is a
/// child of the Skeleton3D it poses, and Godot runs it in the skeleton's
/// modifier pass (its influence blends the result with the pose beneath).
///
/// Each modification it copies the rig's joint transforms from its
/// BrainCharacter onto the skeleton's bones as global (skeleton-space)
/// poses: rigExec's joint pose matrices are asset-space, which is taken as
/// the skeleton's space. A joint maps to the bone named like the last
/// component of its path ("/Ball/Rig/Joints/Root" -> "Root"), unless
/// joint_to_bone names another; the map is resolved once per bind and per
/// skeleton, by name, and bones are written parents first. Joints without
/// a bone are skipped. Blending already happened inside rigExec, so an
/// AnimationTree beneath is overridden at full influence.

#include <godot_cpp/classes/skeleton_modifier3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>

#include <cstdint>
#include <vector>

namespace godot {

class BrainCharacter;

class BrainPoseModifier3D : public SkeletonModifier3D {
    GDCLASS(BrainPoseModifier3D, SkeletonModifier3D)

public:
    void set_character_path(const NodePath &path);
    NodePath get_character_path() const { return _characterPath; }
    /// Joint path -> bone name overrides.
    void set_joint_to_bone(const Dictionary &map);
    Dictionary get_joint_to_bone() const { return _jointToBone; }
    /// Interpolate between the last two brain steps (true) or show the
    /// newest step's pose (false).
    void set_interpolate(bool on) { _interpolate = on; }
    bool get_interpolate() const { return _interpolate; }

    /// The bone each joint was mapped to (-1 for none), for tools and tests.
    PackedInt32Array get_joint_bones() const;

    void _process_modification_with_delta(double delta) override;

protected:
    static void _bind_methods();

private:
    BrainCharacter *_character() const;
    void _remap(BrainCharacter *character, Skeleton3D *skeleton);

    NodePath _characterPath;
    Dictionary _jointToBone;
    bool _interpolate = true;

    // The map: (joint, bone) pairs, parents before children.
    struct Pair {
        int32_t joint;
        int32_t bone;
    };
    std::vector<Pair> _pairs;
    std::vector<int32_t> _jointBones;
    uint64_t _mappedVersion = 0;
    uint64_t _mappedSkeleton = 0;
    uint64_t _mappedCharacter = 0;
};

} // namespace godot

#endif
