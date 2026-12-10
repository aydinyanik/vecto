// VectoCharacterData: an imported Vecto character as a Godot resource.
//
// It holds the binary character (format 0.1, validated on assignment) and one texture
// per atlas page. The .vchar import plugin saves it with the page textures as external
// dependencies; the .vchar.json loader builds it at load time. Nodes that draw the
// character listen to `changed`, which fires whenever the bytes or the pages change,
// for example when the editor reimports the file.
#pragma once

#include "vecto_runtime/character.hpp"

#include <godot_cpp/classes/animation_library.hpp>  // GAME-051
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cstdint>

namespace godot {
class Texture2D;
}

namespace vecto_godot {

class VectoCharacterData : public godot::Resource {
    GDCLASS(VectoCharacterData, godot::Resource)

public:
    VectoCharacterData() = default;

    // The binary character. Assigning loads and validates it; an invalid file leaves
    // the resource empty (is_valid() false) and reports the reason.
    void set_data(const godot::PackedByteArray& bytes);
    godot::PackedByteArray get_data() const;

    // One texture per atlas page, in page order.
    void set_pages(const godot::TypedArray<godot::Texture2D>& pages);
    godot::TypedArray<godot::Texture2D> get_pages() const;

    bool is_valid() const;
    godot::String get_load_error() const;
    godot::String get_character_name() const;
    godot::PackedStringArray get_action_names() const;
    godot::PackedStringArray get_node_names() const;
    // Rest bounds stored in the file, in character space.
    godot::Rect2 get_rest_bounds() const;

    // For the node: the loaded character, or nullptr when invalid. It borrows this
    // resource's bytes and is replaced whenever revision() changes.
    const vecto_runtime::Character* character() const;
    std::uint64_t revision() const;

    // GAME-051: the Actions as an AnimationLibrary, one Animation per Action
    // (animation_library.hpp). Made from the data when first asked for; the same library
    // object then follows every later change of the data (a reimport) in place.
    godot::Ref<godot::AnimationLibrary> get_animation_library();

protected:
    static void _bind_methods();

private:
    godot::PackedByteArray data_;
    godot::TypedArray<godot::Texture2D> pages_;
    vecto_runtime::Character character_;
    bool valid_ = false;
    godot::String load_error_;
    std::uint64_t revision_ = 0;
    // GAME-051: the animation library and the revision it was made from.
    godot::Ref<godot::AnimationLibrary> animations_;
    std::uint64_t animations_revision_ = 0;
};

// Loads and validates `bytes` into `out`; on failure returns false and sets `error`.
// `out` borrows `bytes`.
bool load_character(const godot::PackedByteArray& bytes, vecto_runtime::Character& out, godot::String& error);

}  // namespace vecto_godot
