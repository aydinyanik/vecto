// Resource loader for the JSON form of a character (`name.vchar.json`).
//
// Godot picks importers by the last extension only, so `.vchar.json` cannot have an
// import plugin without claiming every `.json` file of a project. Instead this loader
// recognizes paths ending in `.vchar.json`, converts the JSON to the binary form with
// the runtime's tool library (the reader `vchar` uses) and returns a VectoCharacterData.
// Other `.json` files stay with Godot's own JSON loader.
#pragma once

#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/variant.hpp>

namespace vecto_godot {

class VectoCharacterJsonLoader : public godot::ResourceFormatLoader {
    GDCLASS(VectoCharacterJsonLoader, godot::ResourceFormatLoader)

public:
    godot::PackedStringArray _get_recognized_extensions() const override;
    bool _recognize_path(const godot::String& path, const godot::StringName& type) const override;
    bool _handles_type(const godot::StringName& type) const override;
    godot::String _get_resource_type(const godot::String& path) const override;
    godot::Variant _load(const godot::String& path, const godot::String& original_path, bool use_sub_threads,
                         int32_t cache_mode) const override;

protected:
    static void _bind_methods() {}
};

}  // namespace vecto_godot
