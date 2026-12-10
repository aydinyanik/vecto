// Editor side: the .vchar import plugin and the editor plugin that registers it.
//
// Importing a .vchar validates it with the runtime core and saves a VectoCharacterData
// resource holding the file's bytes and its atlas pages as external texture
// dependencies. The pages are (re)imported through Godot's texture importer with the
// alpha settings the character's alpha mode needs, so every page reaches the node
// premultiplied and without colour bled into transparent texels.
#pragma once

#include <godot_cpp/classes/editor_import_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace vecto_godot {

class VectoCharacterImportPlugin : public godot::EditorImportPlugin {
    GDCLASS(VectoCharacterImportPlugin, godot::EditorImportPlugin)

public:
    godot::String _get_importer_name() const override;
    godot::String _get_visible_name() const override;
    godot::PackedStringArray _get_recognized_extensions() const override;
    godot::String _get_save_extension() const override;
    godot::String _get_resource_type() const override;
    int32_t _get_preset_count() const override;
    godot::String _get_preset_name(int32_t preset_index) const override;
    godot::TypedArray<godot::Dictionary> _get_import_options(const godot::String& path,
                                                             int32_t preset_index) const override;
    bool _get_option_visibility(const godot::String& path, const godot::StringName& option_name,
                                const godot::Dictionary& options) const override;
    float _get_priority() const override;
    int32_t _get_import_order() const override;
    bool _can_import_threaded() const override;
    godot::Error _import(const godot::String& source_file, const godot::String& save_path,
                         const godot::Dictionary& options, const godot::TypedArray<godot::String>& platform_variants,
                         const godot::TypedArray<godot::String>& gen_files) const override;

protected:
    static void _bind_methods() {}
};

class VectoCharacterEditorPlugin : public godot::EditorPlugin {
    GDCLASS(VectoCharacterEditorPlugin, godot::EditorPlugin)

public:
    void _enter_tree() override;
    void _exit_tree() override;

protected:
    static void _bind_methods() {}

private:
    // Live update: reloads characters that are in use into their existing resource
    // objects, so nodes showing them follow a reimport (or a changed .vchar.json).
    void reload_characters(const godot::PackedStringArray& paths);

    godot::Ref<VectoCharacterImportPlugin> import_plugin_;
};

}  // namespace vecto_godot
