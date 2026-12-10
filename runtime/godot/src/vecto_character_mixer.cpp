// GAME-030: VectoCharacter's mixer API (vecto_character.hpp, the mixer block; the rules
// are runtime/spec/format.md section 12). Mixer mode starts with the first play() on a
// track or with a mix time, queue() or clear_track(); setting `action` or `time`, or
// stop(), returns to the single-action playback of GAME-006.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstdint>
#include <string>

namespace vecto_godot {

namespace {

using vecto_runtime::kMaxTracks;
using vecto_runtime::kNone;
using vecto_runtime::kTableMix;

std::string utf8_of(const godot::String& text) {
    const godot::CharString utf8 = text.utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

bool valid_track(int track) {
    if (track >= 0 && track < static_cast<int>(kMaxTracks)) {
        return true;
    }
    godot::UtilityFunctions::push_warning("VectoCharacter: track ", track, " does not exist (tracks are 0 to ",
                                          static_cast<int>(kMaxTracks) - 1, ").");
    return false;
}

double mix_of(double mix) {
    return mix < 0.0 ? kTableMix : mix;
}

}  // namespace

void VectoCharacter::bind_mixer_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;

    ClassDB::bind_method(D_METHOD("queue", "action", "track", "mix"), &VectoCharacter::queue, DEFVAL(0),
                         DEFVAL(-1.0));
    ClassDB::bind_method(D_METHOD("clear_track", "track", "mix"), &VectoCharacter::clear_track, DEFVAL(0.0));
    ClassDB::bind_method(D_METHOD("set_track_weight", "track", "weight"), &VectoCharacter::set_track_weight);
    ClassDB::bind_method(D_METHOD("get_track_weight", "track"), &VectoCharacter::get_track_weight);
    ClassDB::bind_method(D_METHOD("set_track_time_scale", "track", "scale"), &VectoCharacter::set_track_time_scale);
    ClassDB::bind_method(D_METHOD("get_track_time_scale", "track"), &VectoCharacter::get_track_time_scale);
    ClassDB::bind_method(D_METHOD("set_track_additive", "track", "additive"), &VectoCharacter::set_track_additive);
    ClassDB::bind_method(D_METHOD("is_track_additive", "track"), &VectoCharacter::is_track_additive);
    ClassDB::bind_method(D_METHOD("set_track_loop", "track", "loop"), &VectoCharacter::set_track_loop);
    ClassDB::bind_method(D_METHOD("get_track_action", "track"), &VectoCharacter::get_track_action);
    ClassDB::bind_method(D_METHOD("get_track_time", "track"), &VectoCharacter::get_track_time);
    ClassDB::bind_method(D_METHOD("set_mix_time", "from", "to", "seconds"), &VectoCharacter::set_mix_time);
    ClassDB::bind_method(D_METHOD("set_default_mix_time", "seconds"), &VectoCharacter::set_default_mix_time);
    ClassDB::bind_method(D_METHOD("get_default_mix_time"), &VectoCharacter::get_default_mix_time);
    ClassDB::bind_method(D_METHOD("advance", "seconds"), &VectoCharacter::advance);
}

bool VectoCharacter::mixer_active() const {
    return mixing_ && instance_ != nullptr;
}

bool VectoCharacter::enter_mixer() {
    leave_driven();  // GAME-051: a mixer call takes the pose back from an AnimationPlayer
    if (!ensure_instance()) {
        godot::UtilityFunctions::push_warning("VectoCharacter: assign a character before using the mixer.");
        return false;
    }
    if (mixing_) {
        return true;
    }
    mixing_ = true;
    vecto_runtime::Mixer& mixer = instance_->mixer();
    mixer.clear();
    // The action already showing carries into track 0 at its time, so the first
    // crossfade starts from it.
    const std::uint32_t current = instance_->action_index();
    if (current != kNone) {
        mixer.play(0, current, 0.0);
        mixer.set_track_time(0, time_);
    }
    // The single action stays out of the pose while the mixer is in use: an empty mixer
    // shows the setup pose.
    instance_->set_action_index(kNone);
    return true;
}

void VectoCharacter::leave_mixer() {
    if (!mixer_active()) {
        return;
    }
    vecto_runtime::Mixer& mixer = instance_->mixer();
    if (mixer.track_action(0) != kNone) {
        action_ = get_track_action(0);
        time_ = mixer.track_time(0);
    }
    mixer.clear();
    mixing_ = false;
    apply_action();
    pose_current_ = false;
    upload();
}

void VectoCharacter::play_mixed(const godot::String& action, int track, double mix) {
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    if (!action.is_empty()) {
        if (!instance_->mixer().play(static_cast<std::uint32_t>(track), utf8_of(action), mix_of(mix))) {
            godot::UtilityFunctions::push_warning("VectoCharacter: the character has no action named '", action,
                                                  "'.");
            return;
        }
        if (track == 0) {
            action_ = action;
        }
    }
    playing_ = true;
    update_processing();
    pose_current_ = false;
    upload();
}

bool VectoCharacter::queue(const godot::String& action, int track, double mix) {
    if (!valid_track(track) || !enter_mixer()) {
        return false;
    }
    if (!instance_->mixer().queue(static_cast<std::uint32_t>(track), utf8_of(action), mix_of(mix))) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no action named '", action, "'.");
        return false;
    }
    playing_ = true;
    update_processing();
    pose_current_ = false;
    upload();
    return true;
}

void VectoCharacter::clear_track(int track, double mix) {
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    instance_->mixer().clear_track(static_cast<std::uint32_t>(track), mix);
    pose_current_ = false;
    upload();
}

void VectoCharacter::set_track_weight(int track, double weight) {
    if (mixer_active() && track >= 0 && get_track_weight(track) == weight) {
        return;  // GAME-061: the weight it already has changes nothing
    }
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    instance_->mixer().set_track_weight(static_cast<std::uint32_t>(track), weight);
    pose_current_ = false;
    upload();
}

double VectoCharacter::get_track_weight(int track) const {
    if (!mixer_active() || track < 0) {
        return 1.0;
    }
    return instance_->mixer().track_weight(static_cast<std::uint32_t>(track));
}

void VectoCharacter::set_track_time_scale(int track, double scale) {
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    instance_->mixer().set_track_time_scale(static_cast<std::uint32_t>(track), scale);
}

double VectoCharacter::get_track_time_scale(int track) const {
    if (!mixer_active() || track < 0) {
        return 1.0;
    }
    return instance_->mixer().track_time_scale(static_cast<std::uint32_t>(track));
}

void VectoCharacter::set_track_additive(int track, bool additive) {
    if (mixer_active() && track >= 0 && is_track_additive(track) == additive) {
        return;  // GAME-061: unchanged
    }
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    instance_->mixer().set_track_additive(static_cast<std::uint32_t>(track), additive);
    pose_current_ = false;
    upload();
}

bool VectoCharacter::is_track_additive(int track) const {
    return mixer_active() && track >= 0 && instance_->mixer().track_additive(static_cast<std::uint32_t>(track));
}

void VectoCharacter::set_track_loop(int track, bool loop) {
    if (mixer_active() && track >= 0 && instance_->mixer().track_loop(static_cast<std::uint32_t>(track)) == loop) {
        return;  // GAME-061: unchanged
    }
    if (!valid_track(track) || !enter_mixer()) {
        return;
    }
    instance_->mixer().set_track_loop(static_cast<std::uint32_t>(track), loop);
    pose_current_ = false;
    upload();
}

godot::String VectoCharacter::get_track_action(int track) const {
    if (!mixer_active() || track < 0) {
        return godot::String();
    }
    const std::uint32_t action = instance_->mixer().track_action(static_cast<std::uint32_t>(track));
    if (action == kNone) {
        return godot::String();
    }
    const vecto_runtime::Character& character = instance_->character();
    const std::string_view name = character.string(character.action(action).name);
    return godot::String::utf8(name.data(), static_cast<std::int64_t>(name.size()));
}

double VectoCharacter::get_track_time(int track) const {
    if (!mixer_active() || track < 0) {
        return 0.0;
    }
    return instance_->mixer().track_time(static_cast<std::uint32_t>(track));
}

void VectoCharacter::set_mix_time(const godot::String& from, const godot::String& to, double seconds) {
    if (!ensure_instance()) {
        godot::UtilityFunctions::push_warning("VectoCharacter: assign a character before setting mix times.");
        return;
    }
    if (!instance_->mixer().set_mix(utf8_of(from), utf8_of(to), seconds)) {
        godot::UtilityFunctions::push_warning("VectoCharacter: no action named '", from, "' or '", to, "'.");
    }
}

// GAME-050: set_default_mix_time and get_default_mix_time moved to vecto_character_mix_table.cpp
// (the value is kept on the node and given to the mixer again after every load).

void VectoCharacter::advance(double seconds) {
    if (!ensure_instance()) {
        return;
    }
    (void)step_secondary_motion(seconds);  // GAME-021: secondary motion takes the same time
    if (mixer_active()) {
        instance_->mixer().advance(seconds);
    } else {
        const double from = time_;  // GAME-031
        time_ += seconds;
        fire_single_events(from, time_);  // GAME-031
    }
    pose_current_ = false;
    upload();
    emit_events();  // GAME-031
}

}  // namespace vecto_godot
