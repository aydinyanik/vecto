// GAME-052: set_bone, game code's overrides of a node's local position, rotation and scale
// (vecto_runtime::Instance::set_bone_override, runtime/spec/format.md section 19.1). The node
// keeps them by name across character reloads and gives them to each new runtime instance.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>

namespace vecto_godot {

namespace {

using vecto_runtime::BoneChannel;

constexpr std::uint32_t kChannels = 3;

}  // namespace

void VectoCharacter::bind_bone_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_bone", "node", "position", "degrees", "scale", "weight"),
                         &VectoCharacter::set_bone, DEFVAL(1.0));
    ClassDB::bind_method(D_METHOD("set_bone_position", "node", "position", "weight"),
                         &VectoCharacter::set_bone_position, DEFVAL(1.0));
    ClassDB::bind_method(D_METHOD("set_bone_rotation", "node", "degrees", "weight"),
                         &VectoCharacter::set_bone_rotation, DEFVAL(1.0));
    ClassDB::bind_method(D_METHOD("set_bone_scale", "node", "scale", "weight"), &VectoCharacter::set_bone_scale,
                         DEFVAL(1.0));
    ClassDB::bind_method(D_METHOD("clear_bone", "node"), &VectoCharacter::clear_bone);
    ClassDB::bind_method(D_METHOD("clear_bones"), &VectoCharacter::clear_bones);
    ClassDB::bind_method(D_METHOD("is_bone_overridden", "node"), &VectoCharacter::is_bone_overridden);
}

// Stores one channel's override; the caller then gives the overrides to the instance.
bool VectoCharacter::override_bone(const godot::Variant& node, std::uint32_t channel, double x, double y,
                                   double weight) {
    const std::uint32_t index = node_from(node);
    if (index == vecto_runtime::kNone) {
        return false;
    }
    const vecto_runtime::Character& character = instance_->character();
    const bool target = character.node(index).kind ==
                        static_cast<std::uint32_t>(vecto_runtime::NodeKind::external_target);
    if (target || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(weight)) {
        godot::UtilityFunctions::push_warning("VectoCharacter: set_bone refused for ", node,
                                              target ? " (an external target; use set_target)."
                                                     : " (a value is not finite).");
        return false;
    }
    const std::string_view name_view = character.string(character.node(index).name);
    const std::string name(name_view);
    BoneEntry* entry = nullptr;
    for (BoneEntry& existing : bones_) {
        if (existing.name == name) {
            entry = &existing;
        }
    }
    if (entry == nullptr) {
        bones_.push_back(BoneEntry{name});
        entry = &bones_.back();
    }
    // GAME-061: an override it already holds changes nothing (the setters then skip the pose).
    if ((entry->channels & (1u << channel)) == 0 || entry->value[channel][0] != x || entry->value[channel][1] != y ||
        entry->weight[channel] != weight) {
        bone_changed_ = true;
    }
    entry->channels |= 1u << channel;
    entry->value[channel][0] = x;
    entry->value[channel][1] = y;
    entry->weight[channel] = weight;
    return true;
}

bool VectoCharacter::set_bone(const godot::Variant& node, const godot::Vector2& position, double degrees,
                              const godot::Vector2& scale, double weight) {
    // Checked before anything is stored, so a refusal changes nothing.
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(degrees) ||
        !std::isfinite(scale.x) || !std::isfinite(scale.y)) {
        godot::UtilityFunctions::push_warning("VectoCharacter: set_bone refused for ", node,
                                              " (a value is not finite).");
        return false;
    }
    bone_changed_ = false;  // GAME-061
    const bool stored =
        override_bone(node, static_cast<std::uint32_t>(BoneChannel::translate), position.x, position.y, weight) &&
        override_bone(node, static_cast<std::uint32_t>(BoneChannel::rotate), degrees, 0.0, weight) &&
        override_bone(node, static_cast<std::uint32_t>(BoneChannel::scale), scale.x, scale.y, weight);
    if (stored && bone_changed_) {  // GAME-061: an unchanged override poses nothing
        give_bones();
        pose_current_ = false;
        upload();
    }
    return stored;
}

bool VectoCharacter::set_bone_position(const godot::Variant& node, const godot::Vector2& position, double weight) {
    bone_changed_ = false;  // GAME-061
    if (!override_bone(node, static_cast<std::uint32_t>(BoneChannel::translate), position.x, position.y, weight)) {
        return false;
    }
    if (!bone_changed_) {
        return true;  // GAME-061: unchanged
    }
    give_bones();
    pose_current_ = false;
    upload();
    return true;
}

bool VectoCharacter::set_bone_rotation(const godot::Variant& node, double degrees, double weight) {
    bone_changed_ = false;  // GAME-061
    if (!override_bone(node, static_cast<std::uint32_t>(BoneChannel::rotate), degrees, 0.0, weight)) {
        return false;
    }
    if (!bone_changed_) {
        return true;  // GAME-061: unchanged
    }
    give_bones();
    pose_current_ = false;
    upload();
    return true;
}

bool VectoCharacter::set_bone_scale(const godot::Variant& node, const godot::Vector2& scale, double weight) {
    bone_changed_ = false;  // GAME-061
    if (!override_bone(node, static_cast<std::uint32_t>(BoneChannel::scale), scale.x, scale.y, weight)) {
        return false;
    }
    if (!bone_changed_) {
        return true;  // GAME-061: unchanged
    }
    give_bones();
    pose_current_ = false;
    upload();
    return true;
}

bool VectoCharacter::clear_bone(const godot::Variant& node) {
    const std::uint32_t index = node_from(node);
    if (index == vecto_runtime::kNone) {
        return false;
    }
    const std::string name(instance_->character().string(instance_->character().node(index).name));
    for (auto entry = bones_.begin(); entry != bones_.end(); ++entry) {
        if (entry->name == name) {
            bones_.erase(entry);
            give_bones();
            pose_current_ = false;
            upload();
            return true;
        }
    }
    return false;
}

void VectoCharacter::clear_bones() {
    bones_.clear();
    give_bones();
    pose_current_ = false;
    upload();
}

bool VectoCharacter::is_bone_overridden(const godot::Variant& node) {
    const std::uint32_t index = node_from(node);
    return index != vecto_runtime::kNone && instance_->bone_overridden(index);
}

// Gives the stored overrides to the instance; a node the reloaded character lacks is skipped.
void VectoCharacter::give_bones() {
    if (!instance_) {
        return;
    }
    instance_->clear_bone_overrides();
    for (const BoneEntry& entry : bones_) {
        const std::uint32_t index = instance_->character().find_node(entry.name);
        if (index == vecto_runtime::kNone) {
            continue;
        }
        for (std::uint32_t channel = 0; channel < kChannels; ++channel) {
            if ((entry.channels & (1u << channel)) != 0) {
                (void)instance_->set_bone_override(index, static_cast<BoneChannel>(channel), entry.value[channel][0],
                                                   entry.value[channel][1], entry.weight[channel]);
            }
        }
    }
}

}  // namespace vecto_godot
