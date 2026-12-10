// GAME-034: VectoBoneFollower (vecto_bone_follower.hpp).

#include "vecto_bone_follower.hpp"

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/transform2d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace vecto_godot {

void VectoBoneFollower::_bind_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_target", "target"), &VectoBoneFollower::set_target);
    ClassDB::bind_method(D_METHOD("get_target"), &VectoBoneFollower::get_target);
    ClassDB::bind_method(D_METHOD("set_follow_rotation", "follow"), &VectoBoneFollower::set_follow_rotation);
    ClassDB::bind_method(D_METHOD("get_follow_rotation"), &VectoBoneFollower::get_follow_rotation);
    ClassDB::bind_method(D_METHOD("set_follow_scale", "follow"), &VectoBoneFollower::set_follow_scale);
    ClassDB::bind_method(D_METHOD("get_follow_scale"), &VectoBoneFollower::get_follow_scale);
    ClassDB::bind_method(D_METHOD("get_character"), &VectoBoneFollower::get_character);
    ClassDB::bind_method(D_METHOD("update_follow"), &VectoBoneFollower::update_follow);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::STRING, "target"), "set_target", "get_target");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "follow_rotation"), "set_follow_rotation",
                 "get_follow_rotation");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "follow_scale"), "set_follow_scale", "get_follow_scale");
}

void VectoBoneFollower::_notification(int p_what) {
    switch (p_what) {
        case NOTIFICATION_READY:
            set_process_internal(true);
            update_follow();
            break;
        case NOTIFICATION_INTERNAL_PROCESS:
            update_follow();
            break;
        default:
            break;
    }
}

void VectoBoneFollower::set_target(const godot::String& target) {
    target_ = target;
    warned_ = false;
    if (is_inside_tree()) {
        update_follow();
    }
}

godot::String VectoBoneFollower::get_target() const {
    return target_;
}

void VectoBoneFollower::set_follow_rotation(bool follow) {
    follow_rotation_ = follow;
}

bool VectoBoneFollower::get_follow_rotation() const {
    return follow_rotation_;
}

void VectoBoneFollower::set_follow_scale(bool follow) {
    follow_scale_ = follow;
}

bool VectoBoneFollower::get_follow_scale() const {
    return follow_scale_;
}

VectoCharacter* VectoBoneFollower::get_character() const {
    for (godot::Node* node = get_parent(); node != nullptr; node = node->get_parent()) {
        if (auto* character = godot::Object::cast_to<VectoCharacter>(node)) {
            return character;
        }
    }
    return nullptr;
}

void VectoBoneFollower::update_follow() {
    VectoCharacter* character = get_character();
    if (character == nullptr || target_.is_empty() || !is_inside_tree()) {
        return;
    }
    // Attach points are nodes of the same name, so one lookup covers Bones, nodes and points.
    if (character->get_character_node_index(target_) < 0) {
        if (!warned_ && character->get_character_node_count() > 0) {
            godot::UtilityFunctions::push_warning("VectoBoneFollower: the character has no Bone, node or attach point named '",
                                                  target_, "'.");
            warned_ = true;
        }
        return;
    }
    const godot::Transform2D frame = character->get_bone_transform(target_, VectoCharacter::SPACE_GLOBAL);
    const godot::Transform2D own = get_global_transform();
    const real_t rotation = follow_rotation_ ? frame.get_rotation() : own.get_rotation();
    const godot::Size2 scale = follow_scale_ ? frame.get_scale() : own.get_scale();
    set_global_transform(godot::Transform2D(rotation, scale, 0.0f, frame.get_origin()));
}

}  // namespace vecto_godot
