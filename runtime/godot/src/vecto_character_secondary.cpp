// GAME-021: secondary motion of a character's Spring, Delay and Spring Chain constraints
// (vecto_runtime::SecondaryMotion, runtime/spec/format.md section 14.6). Each process frame
// the node gives its runtime instance the frame's time and the node's global transform, so
// hair, tails and antennae swing when the game moves the character, even while no action
// plays. reset_secondary_motion() restarts them at rest (after a jump); teleport_distance
// does that by itself for a move longer than it in one frame.

#include "vecto_character.hpp"

#include "vecto_runtime/constraint_stateful.hpp"

#include <godot_cpp/core/class_db.hpp>

namespace vecto_godot {

void VectoCharacter::bind_secondary_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;
    ClassDB::bind_method(D_METHOD("reset_secondary_motion"), &VectoCharacter::reset_secondary_motion);
    ClassDB::bind_method(D_METHOD("has_secondary_motion"), &VectoCharacter::has_secondary_motion);
    ClassDB::bind_method(D_METHOD("advance_secondary_motion", "seconds"), &VectoCharacter::advance_secondary_motion);
    ClassDB::bind_method(D_METHOD("set_secondary_preroll", "seconds"), &VectoCharacter::set_secondary_preroll);
    ClassDB::bind_method(D_METHOD("get_secondary_preroll"), &VectoCharacter::get_secondary_preroll);
    ClassDB::bind_method(D_METHOD("set_world_gravity", "enabled"), &VectoCharacter::set_world_gravity);
    ClassDB::bind_method(D_METHOD("get_world_gravity"), &VectoCharacter::get_world_gravity);
    ClassDB::bind_method(D_METHOD("set_teleport_distance", "distance"), &VectoCharacter::set_teleport_distance);
    ClassDB::bind_method(D_METHOD("get_teleport_distance"), &VectoCharacter::get_teleport_distance);
    ADD_GROUP("Secondary Motion", "");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "secondary_preroll", godot::PROPERTY_HINT_RANGE,
                              "-1,10,0.01,or_greater,suffix:s"),
                 "set_secondary_preroll", "get_secondary_preroll");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "world_gravity"), "set_world_gravity", "get_world_gravity");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "teleport_distance", godot::PROPERTY_HINT_RANGE,
                              "0,10000,1,or_greater,suffix:px"),
                 "set_teleport_distance", "get_teleport_distance");
    ADD_GROUP("", "");  // GAME-052: later properties stay outside the group
}

void VectoCharacter::reset_secondary_motion() {
    if (instance_) {
        place_secondary_motion();  // it starts at rest where the node stands now
        instance_->secondary_motion().reset();
        pose_current_ = false;
        upload();
    }
}

bool VectoCharacter::has_secondary_motion() const {
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        return false;
    }
    for (std::uint32_t index = 0; index < character->constraint_count(); ++index) {
        if (vecto_runtime::is_stateful_constraint(character->constraint(index).kind)) {
            return true;
        }
    }
    return false;
}

void VectoCharacter::advance_secondary_motion(double seconds) {
    if (step_secondary_motion(seconds)) {
        upload();
    }
}

void VectoCharacter::set_secondary_preroll(double seconds) {
    if ((seconds < 0.0 ? -1.0 : seconds) == secondary_preroll_) {
        return;  // GAME-061: unchanged
    }
    secondary_preroll_ = seconds < 0.0 ? -1.0 : seconds;
    give_secondary_settings();
}

double VectoCharacter::get_secondary_preroll() const {
    return secondary_preroll_;
}

void VectoCharacter::set_world_gravity(bool enabled) {
    if (enabled == world_gravity_) {
        return;  // GAME-061: unchanged
    }
    world_gravity_ = enabled;
    give_secondary_settings();
}

bool VectoCharacter::get_world_gravity() const {
    return world_gravity_;
}

void VectoCharacter::set_teleport_distance(double distance) {
    if ((distance > 0.0 ? distance : 0.0) == teleport_distance_) {
        return;  // GAME-061: unchanged
    }
    teleport_distance_ = distance > 0.0 ? distance : 0.0;
    give_secondary_settings();
}

double VectoCharacter::get_teleport_distance() const {
    return teleport_distance_;
}

void VectoCharacter::give_secondary_settings() {
    if (!instance_) {
        return;
    }
    vecto_runtime::SecondaryMotion& motion = instance_->secondary_motion();
    motion.set_preroll(secondary_preroll_);
    motion.set_world_gravity(world_gravity_);
    motion.set_teleport_distance(teleport_distance_);
    place_secondary_motion();
}

void VectoCharacter::place_secondary_motion() {
    if (!instance_) {
        return;
    }
    // GAME-052: character space reaches the world through the flip.
    const godot::Transform2D placement =
        (is_inside_tree() ? get_global_transform() : get_transform()) * get_character_to_node_transform();
    instance_->secondary_motion().set_placement(placement.columns[0].x, placement.columns[0].y,
                                                placement.columns[1].x, placement.columns[1].y,
                                                placement.columns[2].x, placement.columns[2].y);
}

bool VectoCharacter::step_secondary_motion(double seconds) {
    if (!ensure_instance() || !instance_->secondary_motion().active()) {
        return false;
    }
    // GAME-052: paused off screen, no time is collected (it restarts at rest when visible).
    if (pause_off_screen_ && !on_screen_) {
        return false;
    }
    // A frame whose pose nobody drew (headless, or not yet in view) still takes its time.
    // GAME-052: with an update interval or rate the time is collected for the next pose instead.
    if (!pose_current_ && !lod_active()) {
        (void)evaluate();
    }
    place_secondary_motion();
    instance_->secondary_motion().advance(seconds);
    pose_current_ = false;
    return true;
}

void VectoCharacter::start_secondary_motion() {
    give_secondary_settings();
    if (instance_) {
        instance_->secondary_motion().reset();
    }
}

}  // namespace vecto_godot
