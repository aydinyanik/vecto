// GAME-050: the editor Preview of VectoCharacter (vecto_character.hpp, the GAME-050 block).
//
// Preview Action, Skin, Time and Playing pose the node in the editor's viewport without
// touching what the game starts with: they are separate members, shown by the inspector but
// never stored (no PROPERTY_USAGE_STORAGE) and hidden outside the editor. While a Preview is
// active the instance shows the Preview's Action at Preview Time with the Preview's Skin (blank
// entries show the game's Action and Skin); `action`, `time`, `skin` and `playing` keep their
// values. Preview Playing advances Preview Time at `speed` in the editor (a looping Action
// wraps, a one-shot stops at its end and turns Preview Playing off) and fires no events.
// Changing the game's Action, Skin or Time ends the Preview, so the viewport shows what was
// just picked. While an AnimationPlayer drives the node (GAME-051), the Preview waits.
//
// Debug and editor libraries only: release libraries compile none of this.
#include "vecto_character.hpp"

#ifdef DEBUG_ENABLED

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/variant/char_string.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace vecto_godot {

namespace {

bool in_editor() {
    return godot::Engine::get_singleton()->is_editor_hint();
}

std::string utf8_of(const godot::String& text) {
    const godot::CharString utf8 = text.utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

bool is_preview_property(const godot::StringName& name) {
    return godot::String(name).begins_with("preview_");
}

}  // namespace

void VectoCharacter::validate_editor_property(godot::PropertyInfo& property) const {
    if (!is_preview_property(property.name)) {
        return;
    }
    if (!in_editor()) {
        property.usage = godot::PROPERTY_USAGE_NONE;  // a game has no Preview
        return;
    }
    if (character_.is_null()) {
        return;
    }
    if (property.name == godot::StringName("preview_action")) {
        property.hint_string = choice_hint(character_->get_action_names(), preview_action_);
    } else if (property.name == godot::StringName("preview_skin")) {
        property.hint_string = choice_hint(skin_set_names(), preview_skin_);
    } else if (property.name == godot::StringName("preview_time")) {
        const double length = action_length(preview_action_.is_empty() ? action_ : preview_action_);
        if (length >= 0.0) {
            property.hint_string = godot::String("0,") + godot::String::num(length) + godot::String(",0.001,suffix:s");
        }
    }
}

// Preview values are not saved, so there is nothing to revert to: no revert arrow.
bool VectoCharacter::_property_can_revert(const godot::StringName& p_name) const {
    return is_preview_property(p_name);
}

bool VectoCharacter::_property_get_revert(const godot::StringName& p_name, godot::Variant& r_property) const {
    if (p_name == godot::StringName("preview_action")) {
        r_property = preview_action_;
    } else if (p_name == godot::StringName("preview_skin")) {
        r_property = preview_skin_;
    } else if (p_name == godot::StringName("preview_time")) {
        r_property = get_preview_time();
    } else if (p_name == godot::StringName("preview_playing")) {
        r_property = preview_playing_;
    } else {
        return false;
    }
    return true;
}

void VectoCharacter::start_preview() {
    leave_driven();  // a Preview edit takes the pose back from the Animation panel
    leave_mixer();
    if (preview_active_) {
        return;
    }
    preview_active_ = true;
    preview_time_ = time_;  // starts where the game's Action shows
}

void VectoCharacter::end_preview() {
    if (!preview_active_) {
        return;
    }
    preview_active_ = false;
    preview_action_ = godot::String();
    preview_skin_ = godot::String();
    preview_time_ = 0.0;
    preview_playing_ = false;
    if (instance_) {
        apply_action();
        give_skins();
    }
    pose_current_ = false;
    upload();
    update_processing();
    notify_property_list_changed();
}

void VectoCharacter::apply_preview_action() {
    if (preview_active_ && !preview_action_.is_empty() && instance_) {
        (void)instance_->set_action(utf8_of(preview_action_));
    }
}

void VectoCharacter::give_preview_skin() {
    if (preview_active_ && !preview_skin_.is_empty() && instance_) {
        instance_->clear_skins();
        (void)instance_->add_skin(utf8_of(preview_skin_));
    }
}

void VectoCharacter::set_preview_action(const godot::String& action) {
    if (!in_editor() || (preview_active_ && action == preview_action_)) {
        return;
    }
    start_preview();
    preview_action_ = action;
    preview_time_ = 0.0;
    if (instance_) {
        apply_action();
    }
    pose_current_ = false;
    upload();
    notify_property_list_changed();  // the range of Preview Time follows the Action
}

godot::String VectoCharacter::get_preview_action() const {
    return preview_action_;
}

void VectoCharacter::set_preview_skin(const godot::String& skin_name) {
    if (!in_editor() || (preview_active_ && skin_name == preview_skin_)) {
        return;
    }
    start_preview();
    preview_skin_ = skin_name;
    apply_skins();
}

godot::String VectoCharacter::get_preview_skin() const {
    return preview_skin_;
}

void VectoCharacter::set_preview_time(double seconds) {
    if (!in_editor() || (preview_active_ && seconds == preview_time_)) {
        return;
    }
    start_preview();
    preview_time_ = seconds;
    pose_current_ = false;
    upload();
}

double VectoCharacter::get_preview_time() const {
    return preview_active_ ? preview_time_ : time_;
}

void VectoCharacter::set_preview_playing(bool playing) {
    if (!in_editor() || playing == preview_playing_) {
        return;
    }
    if (playing) {
        start_preview();
        // A one-shot Action played to its end plays again from its start.
        const double length = action_length(preview_action_.is_empty() ? action_ : preview_action_);
        if (length >= 0.0 && preview_time_ >= length && speed_ >= 0.0) {
            preview_time_ = 0.0;
        }
    }
    preview_playing_ = playing;
    update_processing();
}

bool VectoCharacter::get_preview_playing() const {
    return preview_playing_;
}

bool VectoCharacter::editor_wants_process() const {
    return preview_playing_ && in_editor();
}

// The editor's process step: the Preview plays, `playing` does not (it is the game's start).
// Returns false outside the editor.
bool VectoCharacter::editor_process(double seconds, bool secondary) {
    if (!in_editor()) {
        return false;
    }
    if (!preview_playing_ || driven_.active || !ensure_instance()) {
        if (secondary) {
            upload();
        }
        return true;
    }
    preview_time_ += seconds * speed_;
    const std::uint32_t action = instance_->action_index();
    if (action != vecto_runtime::kNone) {
        const vecto_runtime::ActionRecord record = instance_->character().action(action);
        const double rate = record.frame_rate > 0.0f ? static_cast<double>(record.frame_rate) : 1.0;
        const double end = static_cast<double>(record.duration) / rate;
        if (record.loop != 0 && end > 0.0) {
            preview_time_ = std::fmod(preview_time_, end);
            if (preview_time_ < 0.0) {
                preview_time_ += end;
            }
        } else if (speed_ >= 0.0 ? preview_time_ >= end : preview_time_ <= 0.0) {
            preview_time_ = std::clamp(preview_time_, 0.0, end);
            preview_playing_ = false;
            update_processing();
        }
    }
    pose_current_ = false;
    upload();
    return true;
}

}  // namespace vecto_godot

#endif  // DEBUG_ENABLED
