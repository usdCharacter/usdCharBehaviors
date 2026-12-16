#include "godot/brain_pose_modifier.h"

#include "godot/brain_character.h"
#include "godot/variant_convert.h"

#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>

using namespace usdbrain;

namespace godot {

void
BrainPoseModifier3D::set_character_path(const NodePath &path)
{
    _characterPath = path;
    _mappedVersion = 0;
}

void
BrainPoseModifier3D::set_joint_to_bone(const Dictionary &map)
{
    _jointToBone = map;
    _mappedVersion = 0;
}

BrainCharacter *
BrainPoseModifier3D::_character() const
{
    if (!_characterPath.is_empty())
        return Object::cast_to<BrainCharacter>(get_node_or_null(_characterPath));
    // No path: the nearest BrainCharacter above.
    for (Node *n = get_parent(); n; n = n->get_parent())
        if (BrainCharacter *c = Object::cast_to<BrainCharacter>(n))
            return c;
    return nullptr;
}

void
BrainPoseModifier3D::_remap(BrainCharacter *character, Skeleton3D *skeleton)
{
    _pairs.clear();
    const PackedStringArray joints = character->get_joint_paths();
    _jointBones.assign(size_t(joints.size()), -1);
    for (int64_t j = 0; j < joints.size(); ++j) {
        const String path = joints[j];
        String bone = path.get_file();
        if (_jointToBone.has(path))
            bone = _jointToBone[path];
        const int32_t index = int32_t(skeleton->find_bone(bone));
        if (index < 0)
            continue;
        _jointBones[size_t(j)] = index;
        _pairs.push_back({int32_t(j), index});
    }
    // Parents first: sort by depth in the bone hierarchy.
    std::vector<int32_t> depth(size_t(skeleton->get_bone_count()), 0);
    for (int32_t b = 0; b < int32_t(depth.size()); ++b) {
        int32_t d = 0;
        for (int32_t p = int32_t(skeleton->get_bone_parent(b)); p >= 0;
             p = int32_t(skeleton->get_bone_parent(p)))
            ++d;
        depth[size_t(b)] = d;
    }
    std::stable_sort(_pairs.begin(), _pairs.end(), [&](const Pair &a, const Pair &b) {
        return depth[size_t(a.bone)] < depth[size_t(b.bone)];
    });
    _mappedVersion = character->get_bind_version();
    _mappedSkeleton = skeleton->get_instance_id();
    _mappedCharacter = character->get_instance_id();
}

void
BrainPoseModifier3D::_process_modification_with_delta(double)
{
    Skeleton3D *skeleton = get_skeleton();
    BrainCharacter *character = _character();
    if (!skeleton || !character || !character->is_bound())
        return;
    if (_mappedVersion != character->get_bind_version() ||
        _mappedSkeleton != skeleton->get_instance_id() ||
        _mappedCharacter != character->get_instance_id())
        _remap(character, skeleton);
    const CharacterCore *core = character->get_core();
    const float alpha = _interpolate ? float(character->get_interpolation_alpha()) : 1.0f;
    for (const Pair &pair : _pairs) {
        if (size_t(pair.joint) >= core->GetJointCount())
            continue;
        const Xform x = core->InterpolateJoint(size_t(pair.joint), alpha);
        skeleton->set_bone_global_pose(pair.bone, ToTransform3D(x));
    }
}

PackedInt32Array
BrainPoseModifier3D::get_joint_bones() const
{
    PackedInt32Array bones;
    for (int32_t b : _jointBones)
        bones.push_back(b);
    return bones;
}

void
BrainPoseModifier3D::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_character_path", "path"),
                         &BrainPoseModifier3D::set_character_path);
    ClassDB::bind_method(D_METHOD("get_character_path"),
                         &BrainPoseModifier3D::get_character_path);
    ClassDB::bind_method(D_METHOD("set_joint_to_bone", "map"),
                         &BrainPoseModifier3D::set_joint_to_bone);
    ClassDB::bind_method(D_METHOD("get_joint_to_bone"), &BrainPoseModifier3D::get_joint_to_bone);
    ClassDB::bind_method(D_METHOD("set_interpolate", "enabled"),
                         &BrainPoseModifier3D::set_interpolate);
    ClassDB::bind_method(D_METHOD("get_interpolate"), &BrainPoseModifier3D::get_interpolate);
    ClassDB::bind_method(D_METHOD("get_joint_bones"), &BrainPoseModifier3D::get_joint_bones);
    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "character_path",
                              PROPERTY_HINT_NODE_PATH_VALID_TYPES, "BrainCharacter"),
                 "set_character_path", "get_character_path");
    ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "joint_to_bone"), "set_joint_to_bone",
                 "get_joint_to_bone");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "interpolate"), "set_interpolate",
                 "get_interpolate");
}

} // namespace godot
