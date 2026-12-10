// GAME-032: skins in Godot (runtime/spec/format.md section 22). set_skin("knight") shows an
// outfit; add_skin builds a combined skin from several at runtime (a later skin wins a slot both
// list); set_attachment("Hat", "Crown") puts one drawing in a slot; set_slot_color tints a slot.
// The node keeps these across character reloads and gives them to its runtime instance
// (vecto_runtime::Instance::set_skin and the others).

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <string>

namespace vecto_godot {

namespace {

std::string utf8(const godot::String& text) {
    const godot::CharString bytes = text.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

godot::String from_utf8(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<int>(text.size()));
}

}  // namespace

void VectoCharacter::bind_skin_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_skin", "skin_name"), &VectoCharacter::set_skin);
    ClassDB::bind_method(D_METHOD("add_skin", "skin_name"), &VectoCharacter::add_skin);
    ClassDB::bind_method(D_METHOD("clear_skins"), &VectoCharacter::clear_skins);
    ClassDB::bind_method(D_METHOD("reset_skins"), &VectoCharacter::reset_skins);
    ClassDB::bind_method(D_METHOD("get_skins"), &VectoCharacter::get_skins);
    ClassDB::bind_method(D_METHOD("get_skin_names"), &VectoCharacter::get_skin_names);
    ClassDB::bind_method(D_METHOD("set_attachment", "slot_name", "drawing_name"), &VectoCharacter::set_attachment);
    ClassDB::bind_method(D_METHOD("clear_attachment", "slot_name"), &VectoCharacter::clear_attachment);
    ClassDB::bind_method(D_METHOD("set_slot_color", "slot_name", "color"), &VectoCharacter::set_slot_color);
    ClassDB::bind_method(D_METHOD("clear_slot_color", "slot_name"), &VectoCharacter::clear_slot_color);
}

bool VectoCharacter::set_skin(const godot::String& skin_name) {
    const std::string name = utf8(skin_name);
    if (!name.empty() && (!ensure_instance() || instance_->find_skin(name) == vecto_runtime::kNone)) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no skin named '", skin_name, "'.");
        return false;
    }
    skins_.clear();
    if (!name.empty()) {
        skins_.push_back(name);
    }
    skins_chosen_ = true;
    apply_skins();
    return true;
}

bool VectoCharacter::add_skin(const godot::String& skin_name) {
    const std::string name = utf8(skin_name);
    if (!ensure_instance() || instance_->find_skin(name) == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no skin named '", skin_name, "'.");
        return false;
    }
    if (!skins_chosen_) {
        // Start from the skins shown now (the setup skin).
        skins_.clear();
        for (const std::uint32_t skin : instance_->skins()) {
            skins_.emplace_back(instance_->character().string(instance_->character().skin_set(skin).name));
        }
        skins_chosen_ = true;
    }
    std::erase(skins_, name);
    skins_.push_back(name);
    apply_skins();
    return true;
}

void VectoCharacter::clear_skins() {
    skins_.clear();
    skins_chosen_ = true;
    apply_skins();
}

void VectoCharacter::reset_skins() {
    skins_.clear();
    skins_chosen_ = false;
    apply_skins();
}

godot::PackedStringArray VectoCharacter::get_skins() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    for (const std::uint32_t skin : instance_->skins()) {
        names.push_back(from_utf8(instance_->character().string(instance_->character().skin_set(skin).name)));
    }
    return names;
}

godot::PackedStringArray VectoCharacter::get_skin_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t skin = 0; skin < character.skin_set_count(); ++skin) {
        names.push_back(from_utf8(character.string(character.skin_set(skin).name)));
    }
    return names;
}

bool VectoCharacter::set_attachment(const godot::String& slot_name, const godot::String& drawing_name) {
    const std::string slot = utf8(slot_name);
    const std::string drawing = utf8(drawing_name);
    if (!ensure_instance()) {
        return false;
    }
    const std::uint32_t index = instance_->character().find_slot(slot);
    if (index == vecto_runtime::kNone || !instance_->set_attachment(index, drawing)) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the slot '", slot_name, "' has no drawing named '",
                                              drawing_name, "'.");
        return false;
    }
    std::erase_if(attachments_, [&](const auto& entry) { return entry.first == slot; });
    attachments_.emplace_back(slot, drawing);
    apply_skins();
    return true;
}

bool VectoCharacter::clear_attachment(const godot::String& slot_name) {
    const std::string slot = utf8(slot_name);
    std::erase_if(attachments_, [&](const auto& entry) { return entry.first == slot; });
    apply_skins();
    return true;
}

bool VectoCharacter::set_slot_color(const godot::String& slot_name, const godot::Color& color) {
    const std::string slot = utf8(slot_name);
    if (!ensure_instance() || instance_->character().find_slot(slot) == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no slot named '", slot_name, "'.");
        return false;
    }
    std::erase_if(slot_colors_, [&](const auto& entry) { return entry.first == slot; });
    slot_colors_.emplace_back(slot, color);
    apply_skins();
    return true;
}

bool VectoCharacter::clear_slot_color(const godot::String& slot_name) {
    const std::string slot = utf8(slot_name);
    std::erase_if(slot_colors_, [&](const auto& entry) { return entry.first == slot; });
    apply_skins();
    return true;
}

void VectoCharacter::give_skins() {
    if (!instance_) {
        return;
    }
    if (skins_chosen_) {
        instance_->clear_skins();
        for (const std::string& name : skins_) {
            (void)instance_->add_skin(name);
        }
    } else {
        instance_->reset_skins();
    }
#ifdef DEBUG_ENABLED
    give_preview_skin();  // GAME-050: the editor Preview's Skin replaces what the viewport shows
#endif
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t slot = 0; slot < character.slot_count(); ++slot) {
        (void)instance_->clear_attachment(slot);
        (void)instance_->clear_slot_tint(slot);
    }
    for (const auto& [slot, drawing] : attachments_) {
        const std::uint32_t index = character.find_slot(slot);
        if (index != vecto_runtime::kNone) {
            (void)instance_->set_attachment(index, drawing);
        }
    }
    for (const auto& [slot, color] : slot_colors_) {
        const std::uint32_t index = character.find_slot(slot);
        if (index != vecto_runtime::kNone) {
            (void)instance_->set_slot_tint(index, color.r, color.g, color.b, color.a);
        }
    }
}

// GAME-050: the `skin` property. One Skin is set_skin; empty is reset_skins (the setup skins).
// It reads the Skin game code or the scene chose (the first of a combination), empty while the
// setup skins show, so a scene that never chose a Skin saves none.
void VectoCharacter::_set_skin_property(const godot::String& skin_name) {
#ifdef DEBUG_ENABLED
    end_preview();  // the viewport shows what was just picked
#endif
    const bool unchanged = skin_name.is_empty()
                               ? !skins_chosen_
                               : skins_chosen_ && skins_.size() == 1 && skins_.front() == utf8(skin_name);
    if (unchanged) {
        return;
    }
    if (skin_name.is_empty()) {
        reset_skins();
    } else {
        (void)set_skin(skin_name);
    }
#ifdef DEBUG_ENABLED
    notify_property_list_changed();
#endif
}

godot::String VectoCharacter::_get_skin_property() const {
    if (!skins_chosen_ || skins_.empty()) {
        return godot::String();
    }
    return from_utf8(skins_.front());
}

// Gives the stored skins, attachments and colors to the instance and refreshes the drawn pose.
void VectoCharacter::apply_skins() {
    give_skins();
    pose_current_ = false;
    upload();
}

}  // namespace vecto_godot
