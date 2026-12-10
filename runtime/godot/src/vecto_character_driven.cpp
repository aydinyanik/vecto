// GAME-051: VectoCharacter driven by an AnimationPlayer or AnimationTree (vecto_character.hpp,
// the GAME-051 block; the property layout and the layer weights are in driven_layers.hpp).
//
// The animation system writes actions/<key>/time and actions/<key>/weight. Each write stores
// the value and marks the layers stale; the pose is made once, when it is next needed (a
// query such as get_character_node_transform, or the deferred redraw queued by the first
// write of a frame), so a frame that writes 2 values per Action poses the character once.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/char_string.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_godot {

namespace {

std::string utf8_name(const godot::StringName& name) {
    const godot::CharString utf8 = godot::String(name).utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

godot::String string_of(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<int64_t>(text.size()));
}

}  // namespace

void VectoCharacter::bind_driven_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;

    ClassDB::bind_method(D_METHOD("_animation_event", "action", "name", "integer", "number", "text"),
                         &VectoCharacter::_animation_event);
}

bool VectoCharacter::prepare_driven() {
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        return false;
    }
    driven_.prepare(*character, character_->revision());
    return true;
}

bool VectoCharacter::_set(const godot::StringName& p_name, const godot::Variant& p_value) {
    if (set_mix_row(p_name, p_value)) {
        return true;  // GAME-050: a Mix Times row
    }
    if (!godot::String(p_name).begins_with("actions/") || !prepare_driven()) {
        return false;
    }
    const DrivenProperty property = parse_driven_property(utf8_name(p_name), driven_.keys);
    if (property.action == vecto_runtime::kNone) {
        return false;
    }
    const double value = p_value;
    std::vector<double>& values = property.weight ? driven_.weight : driven_.time;
    if (values[property.action] != value || !driven_.active) {
        values[property.action] = value;
        driven_.dirty = true;
    }
    if (!driven_.active) {
        // The animation system takes over: the node's own playback and the mixer stop.
        leave_mixer();
        playing_ = false;
        update_processing();
        driven_.active = true;
    }
    if (driven_.dirty && !driven_.flush_pending) {
        driven_.flush_pending = true;
        callable_mp(this, &VectoCharacter::flush_driven).call_deferred();
    }
    return true;
}

bool VectoCharacter::_get(const godot::StringName& p_name, godot::Variant& r_ret) const {
    if (get_mix_row(p_name, r_ret)) {
        return true;  // GAME-050: a Mix Times row
    }
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr || !godot::String(p_name).begins_with("actions/")) {
        return false;
    }
    const bool current = driven_.revision == character_->revision() && driven_.keys.size() == character->action_count();
    const std::vector<std::string> keys = current ? std::vector<std::string>() : action_keys(*character);
    const DrivenProperty property = parse_driven_property(utf8_name(p_name), current ? driven_.keys : keys);
    if (property.action == vecto_runtime::kNone) {
        return false;
    }
    const std::vector<double>& values = property.weight ? driven_.weight : driven_.time;
    r_ret = current ? values[property.action] : 0.0;
    return true;
}

void VectoCharacter::_get_property_list(godot::List<godot::PropertyInfo>* p_list) const {
    append_mix_rows(p_list);  // GAME-050: the Mix Times rows, also without a character
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        return;
    }
    for (const std::string& key : action_keys(*character)) {
        const std::string path = "actions/" + key + "/";
        p_list->push_back(godot::PropertyInfo(godot::Variant::FLOAT, string_of(path + "time"),
                                              godot::PROPERTY_HINT_NONE, "suffix:s", godot::PROPERTY_USAGE_EDITOR));
        p_list->push_back(godot::PropertyInfo(godot::Variant::FLOAT, string_of(path + "weight"),
                                              godot::PROPERTY_HINT_RANGE, "0,1,0.001", godot::PROPERTY_USAGE_EDITOR));
    }
}

void VectoCharacter::apply_driven() {
    if (!driven_.active || instance_ == nullptr || !prepare_driven() || !driven_.dirty) {
        return;
    }
    build_driven_layers(driven_);
    instance_->mixer().set_driven(driven_.layers);
    driven_.dirty = false;
    pose_current_ = false;
}

void VectoCharacter::leave_driven() {
    if (!driven_.active) {
        return;
    }
    driven_.active = false;
    driven_.dirty = false;
    if (instance_ != nullptr) {
        instance_->mixer().clear_driven();
    }
    pose_current_ = false;
}

void VectoCharacter::flush_driven() {
    driven_.flush_pending = false;
    if (driven_.active) {
        upload();
    }
}

void VectoCharacter::_animation_event(const godot::String& action, const godot::String& name, int64_t integer,
                                      double number, const godot::String& text) {
    double share = 1.0;
    if (driven_.active) {
        const godot::CharString utf8 = action.utf8();
        const std::string key(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
        share = 0.0;
        for (std::size_t index = 0; index < driven_.keys.size(); ++index) {
            if (driven_.keys[index] == key) {
                share = driven_share(driven_, static_cast<std::uint32_t>(index));
                break;
            }
        }
    }
    // The rule of the mixer (runtime/spec/format.md section 13.3): an Action fires while its
    // share of the pose is at least the threshold, and never at a share of 0.
    if (!(share > 0.0) || share < event_threshold_) {
        return;
    }
    emit_signal("event", name, integer, number, text);
}

}  // namespace vecto_godot
