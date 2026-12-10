// GAME-020: targets game code sets for a character's constraints, for example the hand target
// of an IK arm: set_target("hand_ik", position). The node keeps them across character
// reloads and gives them to its runtime instance (vecto_runtime::Instance::set_target).

#include "vecto_character.hpp"

#include "vecto_runtime/constraint_format.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <limits>
#include <string>

namespace vecto_godot {

namespace {

std::string utf8(const godot::String& text) {
    const godot::CharString bytes = text.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

}  // namespace

void VectoCharacter::bind_target_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_target", "node_name", "position"), &VectoCharacter::set_target);
    ClassDB::bind_method(D_METHOD("set_target_rotation", "node_name", "degrees"), &VectoCharacter::set_target_rotation);
    ClassDB::bind_method(D_METHOD("clear_target", "node_name"), &VectoCharacter::clear_target);
    ClassDB::bind_method(D_METHOD("clear_targets"), &VectoCharacter::clear_targets);
    ClassDB::bind_method(D_METHOD("get_target_names"), &VectoCharacter::get_target_names);
}

VectoCharacter::TargetEntry* VectoCharacter::target_entry(const godot::String& node_name, bool create) {
    if (!ensure_instance() || instance_->character().find_node(utf8(node_name)) == vecto_runtime::kNone) {
        return nullptr;
    }
    const std::string name = utf8(node_name);
    for (TargetEntry& entry : targets_) {
        if (entry.name == name) {
            return &entry;
        }
    }
    if (!create) {
        return nullptr;
    }
    targets_.push_back(TargetEntry{name});
    return &targets_.back();
}

bool VectoCharacter::set_target(const godot::String& node_name, const godot::Vector2& position) {
    TargetEntry* entry = target_entry(node_name, true);
    if (entry == nullptr) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no node named '", node_name, "'.");
        return false;
    }
    if (entry->position && entry->x == position.x && entry->y == position.y) {
        return true;  // GAME-061: the target it already has changes nothing
    }
    entry->position = true;
    entry->x = position.x;
    entry->y = position.y;
    apply_targets();
    return true;
}

bool VectoCharacter::set_target_rotation(const godot::String& node_name, double degrees) {
    TargetEntry* entry = target_entry(node_name, true);
    if (entry == nullptr) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no node named '", node_name, "'.");
        return false;
    }
    if (entry->rotation && entry->degrees == degrees) {
        return true;  // GAME-061: unchanged
    }
    entry->rotation = true;
    entry->degrees = degrees;
    apply_targets();
    return true;
}

bool VectoCharacter::clear_target(const godot::String& node_name) {
    const std::string name = utf8(node_name);
    for (auto entry = targets_.begin(); entry != targets_.end(); ++entry) {
        if (entry->name == name) {
            targets_.erase(entry);
            apply_targets();
            return true;
        }
    }
    return false;
}

void VectoCharacter::clear_targets() {
    targets_.clear();
    apply_targets();
}

godot::PackedStringArray VectoCharacter::get_target_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    std::vector<bool> used(character.node_count(), false);
    for (std::uint32_t index = 0; index < character.node_count(); ++index) {
        used[index] = character.node(index).kind == static_cast<std::uint32_t>(vecto_runtime::NodeKind::external_target);
    }
    for (std::uint32_t index = 0; index < character.constraint_count(); ++index) {
        const vecto_runtime::ConstraintRecord record = character.constraint(index);
        for (const std::uint32_t node : {record.end_target, record.bend_target}) {
            if (node != vecto_runtime::kNone) {
                used[node] = true;
            }
        }
        for (std::uint32_t target = 0; target < record.target_count; ++target) {
            used[character.constraint_target(record.first_target + target).node] = true;
        }
    }
    for (std::uint32_t index = 0; index < character.node_count(); ++index) {
        if (used[index]) {
            names.push_back(godot::String::utf8(character.string(character.node(index).name).data(),
                                                static_cast<int>(character.string(character.node(index).name).size())));
        }
    }
    return names;
}

// Gives the stored targets to the instance.
void VectoCharacter::give_targets() {
    if (!instance_) {
        return;
    }
    instance_->clear_targets();
    for (const TargetEntry& entry : targets_) {
        // GAME-052: targets are given in node space; the core takes character space (the flip).
        if (entry.position) {
            (void)instance_->set_target(entry.name, entry.x * flip_x(), entry.y * flip_y());
        }
        if (entry.rotation) {
            (void)instance_->set_target_rotation(entry.name, flip_degrees(entry.degrees));
        }
    }
}

// Gives the stored targets to the instance and refreshes the drawn pose.
void VectoCharacter::apply_targets() {
    give_targets();
    lod_grow_culling();  // GAME-052: the culling bounds take in a new target at once
    pose_current_ = false;
    upload();
}

// Targets the game moves can carry the character beyond every authored pose. GAME-052: instead
// of unbounded culling bounds, the culling bounds (reach_) take in every target position the game
// set, in character space; each drawn pose widens them too (vecto_character_lod.cpp).
void VectoCharacter::widen_reach_for_targets() {
    for (const TargetEntry& entry : targets_) {
        if (entry.position) {
            reach_.add(static_cast<float>(entry.x * flip_x()), static_cast<float>(entry.y * flip_y()));
        }
    }
}

}  // namespace vecto_godot
