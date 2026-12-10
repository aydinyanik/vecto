#include "vecto_character_data.hpp"

#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/property_info.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <span>
#include <string_view>

namespace vecto_godot {

namespace {

godot::String to_godot(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<std::int64_t>(text.size()));
}

}  // namespace

bool load_character(const godot::PackedByteArray& bytes, vecto_runtime::Character& out, godot::String& error) {
    const std::span<const std::uint8_t> view(bytes.ptr(), static_cast<std::size_t>(bytes.size()));
    const vecto_runtime::LoadStatus status = vecto_runtime::Character::load(view, out);
    if (!status.ok()) {
        error = to_godot(status.message);
        out = vecto_runtime::Character();
        return false;
    }
    error = godot::String();
    return true;
}

void VectoCharacterData::_bind_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;

    ClassDB::bind_method(D_METHOD("set_data", "bytes"), &VectoCharacterData::set_data);
    ClassDB::bind_method(D_METHOD("get_data"), &VectoCharacterData::get_data);
    ClassDB::bind_method(D_METHOD("set_pages", "pages"), &VectoCharacterData::set_pages);
    ClassDB::bind_method(D_METHOD("get_pages"), &VectoCharacterData::get_pages);
    ClassDB::bind_method(D_METHOD("is_valid"), &VectoCharacterData::is_valid);
    ClassDB::bind_method(D_METHOD("get_load_error"), &VectoCharacterData::get_load_error);
    ClassDB::bind_method(D_METHOD("get_character_name"), &VectoCharacterData::get_character_name);
    ClassDB::bind_method(D_METHOD("get_action_names"), &VectoCharacterData::get_action_names);
    ClassDB::bind_method(D_METHOD("get_node_names"), &VectoCharacterData::get_node_names);
    ClassDB::bind_method(D_METHOD("get_rest_bounds"), &VectoCharacterData::get_rest_bounds);
    // GAME-051: the Actions as an AnimationLibrary.
    ClassDB::bind_method(D_METHOD("get_animation_library"), &VectoCharacterData::get_animation_library);

    // The bytes are stored but not shown: they change by re-exporting from Vecto.
    ADD_PROPERTY(PropertyInfo(godot::Variant::PACKED_BYTE_ARRAY, "data", godot::PROPERTY_HINT_NONE, "",
                              godot::PROPERTY_USAGE_STORAGE),
                 "set_data", "get_data");
    ADD_PROPERTY(PropertyInfo(godot::Variant::ARRAY, "pages", godot::PROPERTY_HINT_ARRAY_TYPE, "Texture2D"),
                 "set_pages", "get_pages");
}

void VectoCharacterData::set_data(const godot::PackedByteArray& bytes) {
    // The character borrows data_, so the old view is dropped before the bytes change.
    character_ = vecto_runtime::Character();
    data_ = bytes;
    valid_ = false;
    load_error_ = godot::String();
    if (!data_.is_empty()) {
        valid_ = load_character(data_, character_, load_error_);
        if (!valid_) {
            godot::UtilityFunctions::push_error("VectoCharacterData: invalid character: ", load_error_);
        }
    }
    ++revision_;
    // GAME-051: a library handed out before follows the new data in place.
    if (animations_.is_valid()) {
        get_animation_library();
    }
    emit_changed();
}

godot::PackedByteArray VectoCharacterData::get_data() const {
    return data_;
}

void VectoCharacterData::set_pages(const godot::TypedArray<godot::Texture2D>& pages) {
    pages_ = pages;
    ++revision_;
    emit_changed();
}

godot::TypedArray<godot::Texture2D> VectoCharacterData::get_pages() const {
    return pages_;
}

bool VectoCharacterData::is_valid() const {
    return valid_;
}

godot::String VectoCharacterData::get_load_error() const {
    return load_error_;
}

godot::String VectoCharacterData::get_character_name() const {
    if (!valid_) {
        return godot::String();
    }
    return to_godot(character_.string(character_.info().name));
}

godot::PackedStringArray VectoCharacterData::get_action_names() const {
    godot::PackedStringArray names;
    if (!valid_) {
        return names;
    }
    for (std::uint32_t index = 0; index < character_.action_count(); ++index) {
        names.push_back(to_godot(character_.string(character_.action(index).name)));
    }
    return names;
}

godot::PackedStringArray VectoCharacterData::get_node_names() const {
    godot::PackedStringArray names;
    if (!valid_) {
        return names;
    }
    for (std::uint32_t index = 0; index < character_.node_count(); ++index) {
        names.push_back(to_godot(character_.string(character_.node(index).name)));
    }
    return names;
}

godot::Rect2 VectoCharacterData::get_rest_bounds() const {
    if (!valid_) {
        return godot::Rect2();
    }
    const vecto_runtime::InfoRecord info = character_.info();
    return godot::Rect2(info.bounds_x, info.bounds_y, info.bounds_width, info.bounds_height);
}

const vecto_runtime::Character* VectoCharacterData::character() const {
    return valid_ ? &character_ : nullptr;
}

std::uint64_t VectoCharacterData::revision() const {
    return revision_;
}

}  // namespace vecto_godot
