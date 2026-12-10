// GAME-022: controls game code sets for a character, for example a blink slider:
// set_control("blink", 1.0). The node keeps them across character reloads and gives them to its
// runtime instance (vecto_runtime::Instance::set_control); the pose sets they drive change the
// pose as `vchar pose ... --control` computes it.

#include "vecto_character.hpp"

#include "vecto_runtime/controls.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <string>

namespace vecto_godot {

namespace {

std::string utf8(const godot::String& text) {
    const godot::CharString bytes = text.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

}  // namespace

void VectoCharacter::bind_control_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_control", "control_name", "value"), &VectoCharacter::set_control);
    ClassDB::bind_method(D_METHOD("set_control_vector", "control_name", "value"), &VectoCharacter::set_control_vector);
    ClassDB::bind_method(D_METHOD("get_control", "control_name"), &VectoCharacter::get_control);
    ClassDB::bind_method(D_METHOD("get_control_vector", "control_name"), &VectoCharacter::get_control_vector);
    ClassDB::bind_method(D_METHOD("clear_control", "control_name"), &VectoCharacter::clear_control);
    ClassDB::bind_method(D_METHOD("clear_controls"), &VectoCharacter::clear_controls);
    ClassDB::bind_method(D_METHOD("get_control_names"), &VectoCharacter::get_control_names);
    ClassDB::bind_method(D_METHOD("get_control_range", "control_name"), &VectoCharacter::get_control_range);
}

bool VectoCharacter::set_control(const godot::String& control_name, double value) {
    if (!ensure_instance() || vecto_runtime::find_control(instance_->character(), utf8(control_name)) == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no control named '", control_name, "'.");
        return false;
    }
    const std::string name = utf8(control_name);
    for (ControlEntry& entry : controls_) {
        if (entry.name == name) {
            if (entry.x == value) {
                return true;  // GAME-061: the value it already has changes nothing
            }
            entry.x = value;
            apply_controls();
            return true;
        }
    }
    controls_.push_back(ControlEntry{name, value, 0.0, false});
    apply_controls();
    return true;
}

bool VectoCharacter::set_control_vector(const godot::String& control_name, const godot::Vector2& value) {
    if (!ensure_instance() || vecto_runtime::find_control(instance_->character(), utf8(control_name)) == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no control named '", control_name, "'.");
        return false;
    }
    const std::string name = utf8(control_name);
    for (ControlEntry& entry : controls_) {
        if (entry.name == name) {
            if (entry.vector && entry.x == value.x && entry.y == value.y) {
                return true;  // GAME-061: unchanged
            }
            entry = ControlEntry{name, value.x, value.y, true};
            apply_controls();
            return true;
        }
    }
    controls_.push_back(ControlEntry{name, value.x, value.y, true});
    apply_controls();
    return true;
}

double VectoCharacter::get_control(const godot::String& control_name) {
    return get_control_vector(control_name).x;
}

godot::Vector2 VectoCharacter::get_control_vector(const godot::String& control_name) {
    double x = 0.0;
    double y = 0.0;
    if (!ensure_instance() || !instance_->control_value(utf8(control_name), x, y)) {
        return godot::Vector2();
    }
    return godot::Vector2(static_cast<float>(x), static_cast<float>(y));
}

bool VectoCharacter::clear_control(const godot::String& control_name) {
    const std::string name = utf8(control_name);
    for (auto entry = controls_.begin(); entry != controls_.end(); ++entry) {
        if (entry->name == name) {
            controls_.erase(entry);
            apply_controls();
            return true;
        }
    }
    return false;
}

void VectoCharacter::clear_controls() {
    controls_.clear();
    apply_controls();
}

godot::PackedStringArray VectoCharacter::get_control_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.control_count(); ++index) {
        const std::string_view name = character.string(character.control(index).name);
        names.push_back(godot::String::utf8(name.data(), static_cast<int>(name.size())));
    }
    return names;
}

godot::Dictionary VectoCharacter::get_control_range(const godot::String& control_name) {
    godot::Dictionary range;
    if (!ensure_instance()) {
        return range;
    }
    const vecto_runtime::Character& character = instance_->character();
    const std::uint32_t index = vecto_runtime::find_control(character, utf8(control_name));
    if (index == vecto_runtime::kNone) {
        return range;
    }
    const vecto_runtime::ControlRecord control = character.control(index);
    const bool region = control.kind == static_cast<std::uint32_t>(vecto_runtime::ControlKind::region);
    range["kind"] = region ? "region" : "slider";
    range["min"] = godot::Vector2(control.minimum_x, control.minimum_y);
    range["max"] = godot::Vector2(control.maximum_x, control.maximum_y);
    range["neutral"] = godot::Vector2(control.neutral_x, control.neutral_y);
    range["step"] = control.step;
    return range;
}

// Gives the stored controls to the instance.
void VectoCharacter::give_controls() {
    if (!instance_) {
        return;
    }
    instance_->clear_controls();
    for (const ControlEntry& entry : controls_) {
        if (entry.vector) {
            (void)instance_->set_control(entry.name, entry.x, entry.y);
        } else {
            (void)instance_->set_control(entry.name, entry.x);
        }
    }
    // GAME-052: no unbounded culling bounds for characters with pose sets; the culling bounds
    // grow with every drawn pose instead (runtime/spec/format.md section 19.4).
}

// Gives the stored controls to the instance and refreshes the drawn pose.
void VectoCharacter::apply_controls() {
    give_controls();
    pose_current_ = false;
    upload();
}

}  // namespace vecto_godot
