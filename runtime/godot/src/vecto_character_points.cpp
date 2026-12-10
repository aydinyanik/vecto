// GAME-034: bounds, clips and attach points on a VectoCharacter (runtime/spec/format.md section
// 20). Every query reads the drawn pose through evaluate(), as the GAME-052 queries do, so
// between level-of-detail update frames it agrees with what the player sees.

#include "vecto_character.hpp"

#include "vecto_runtime/clip_bounds.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <string>

namespace vecto_godot {

namespace {

std::string utf8(const godot::String& value) {
    const godot::CharString bytes = value.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

godot::String text(std::string_view value) {
    return godot::String::utf8(value.data(), static_cast<int>(value.size()));
}

}  // namespace

void VectoCharacter::bind_point_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("get_bounds_names"), &VectoCharacter::get_bounds_names);
    ClassDB::bind_method(D_METHOD("get_clip_names"), &VectoCharacter::get_clip_names);
    ClassDB::bind_method(D_METHOD("get_attach_point_names"), &VectoCharacter::get_attach_point_names);
    ClassDB::bind_method(D_METHOD("is_point_in_bounds", "bounds", "point", "space"),
                         &VectoCharacter::is_point_in_bounds, DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("hit_test_bounds", "point", "space"), &VectoCharacter::hit_test_bounds,
                         DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("get_attach_point_transform", "point", "space"),
                         &VectoCharacter::get_attach_point_transform, DEFVAL(SPACE_NODE));
}

godot::PackedStringArray VectoCharacter::get_bounds_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
        if (character.shape(index).kind == static_cast<std::uint32_t>(vecto_runtime::ShapeKind::bounds)) {
            names.push_back(text(character.string(character.shape(index).name)));
        }
    }
    return names;
}

godot::PackedStringArray VectoCharacter::get_clip_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
        if (character.shape(index).kind == static_cast<std::uint32_t>(vecto_runtime::ShapeKind::clip)) {
            names.push_back(text(character.string(character.shape(index).name)));
        }
    }
    return names;
}

godot::PackedStringArray VectoCharacter::get_attach_point_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.attach_point_count(); ++index) {
        names.push_back(text(character.string(character.attach_point(index).name)));
    }
    return names;
}

bool VectoCharacter::is_point_in_bounds(const godot::String& bounds, const godot::Vector2& point, int space) {
    if (!ensure_instance()) {
        return false;
    }
    const std::uint32_t shape = vecto_runtime::find_bounds(instance_->character(), utf8(bounds));
    if (shape == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no bounds named ", bounds, ".");
        return false;
    }
    if (!evaluate()) {
        return false;
    }
    const godot::Vector2 at = character_to_space(space).affine_inverse().xform(point);
    return vecto_runtime::shape_contains(*instance_, shape, at.x, at.y);
}

godot::String VectoCharacter::hit_test_bounds(const godot::Vector2& point, int space) {
    if (!evaluate()) {
        return godot::String();
    }
    const godot::Vector2 at = character_to_space(space).affine_inverse().xform(point);
    const std::uint32_t shape = vecto_runtime::hit_test_bounds(*instance_, at.x, at.y);
    if (shape == vecto_runtime::kNone) {
        return godot::String();
    }
    return text(instance_->character().string(instance_->character().shape(shape).name));
}

godot::Transform2D VectoCharacter::get_attach_point_transform(const godot::String& point, int space) {
    if (!ensure_instance()) {
        return godot::Transform2D();
    }
    const std::uint32_t index = vecto_runtime::find_attach_point(instance_->character(), utf8(point));
    if (index == vecto_runtime::kNone) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no attach point named ", point, ".");
        return godot::Transform2D();
    }
    // An attach point's frame is its node's joint frame (spec section 23.3).
    return get_bone_transform(static_cast<int64_t>(instance_->character().attach_point(index).node), space);
}

bool VectoCharacter::inside_clip(std::uint32_t slot, const godot::Vector2& at) const {
    const vecto_runtime::Character& character = instance_->character();
    const std::uint32_t clip = vecto_runtime::clip_of_slot(character, slot);
    return clip == vecto_runtime::kNone || vecto_runtime::shape_contains(*instance_, clip, at.x, at.y);
}

void VectoCharacter::append_bounds_hits(godot::Array& hits, const godot::Vector2& at) const {
    const vecto_runtime::Character& character = instance_->character();
    int64_t bounds_index = -1;  // the index in get_bounds_names()
    for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
        const vecto_runtime::ShapeRecord shape = character.shape(index);
        if (shape.kind != static_cast<std::uint32_t>(vecto_runtime::ShapeKind::bounds)) {
            continue;
        }
        ++bounds_index;
        if (!vecto_runtime::shape_contains(*instance_, index, at.x, at.y)) {
            continue;
        }
        godot::Dictionary entry;
        entry["bounds"] = text(character.string(shape.name));
        entry["bounds_index"] = bounds_index;
        entry["kind"] = "bounds";
        hits.push_back(entry);
    }
}

}  // namespace vecto_godot
