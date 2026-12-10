// GAME-012: reading back a mesh item's index buffer (vecto_character.hpp). It shows the
// triangle order the item draws now, which a keyed In Front changes; the headless check
// (test_project/check_order.gd) compares it with `vchar pose --indices`.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace vecto_godot {

void VectoCharacter::bind_order_methods() {
    godot::ClassDB::bind_method(godot::D_METHOD("get_mesh_draw_indices", "slot_name"),
                                &VectoCharacter::get_mesh_draw_indices);
    godot::ClassDB::bind_method(godot::D_METHOD("get_slot_draw_order"),
                                &VectoCharacter::get_slot_draw_order);  // GAME-035
}

godot::PackedInt32Array VectoCharacter::get_mesh_draw_indices(const godot::String& slot_name) {
    upload();
    if (!instance_) {
        return {};
    }
    const vecto_runtime::Character& character = instance_->character();
    const godot::CharString utf8 = slot_name.utf8();
    const std::string name(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
    for (std::uint32_t slot = 0; slot < character.slot_count(); ++slot) {
        if (character.string(character.slot(slot).name) == name) {
            return meshes_.drawn_indices(slot);
        }
    }
    return {};
}

// GAME-035: the order the slots' canvas items draw in now. Without Draw Order every slot keeps
// its file order, which is also the order its items draw in.
godot::PackedStringArray VectoCharacter::get_slot_draw_order() {
    upload();
    godot::PackedStringArray names;
    if (!instance_) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    const std::span<const std::uint32_t> applied = draw_order_render_.applied();
    const std::uint32_t count = applied.empty() ? character.slot_count() : static_cast<std::uint32_t>(applied.size());
    for (std::uint32_t place = 0; place < count; ++place) {
        const std::uint32_t slot = applied.empty() ? place : applied[place];
        names.push_back(godot::String::utf8(character.string(character.slot(slot).name).data(),
                                            static_cast<int64_t>(character.string(character.slot(slot).name).size())));
    }
    return names;
}

}  // namespace vecto_godot
