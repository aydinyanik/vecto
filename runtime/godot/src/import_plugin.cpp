#include "import_plugin.hpp"

#include "vecto_character_data.hpp"

#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <initializer_list>
#include <string_view>

namespace vecto_godot {

godot::String VectoCharacterImportPlugin::_get_importer_name() const {
    return "vecto.character";
}

godot::String VectoCharacterImportPlugin::_get_visible_name() const {
    return "Vecto Character";
}

godot::PackedStringArray VectoCharacterImportPlugin::_get_recognized_extensions() const {
    godot::PackedStringArray extensions;
    extensions.push_back("vchar");
    return extensions;
}

godot::String VectoCharacterImportPlugin::_get_save_extension() const {
    return "res";
}

godot::String VectoCharacterImportPlugin::_get_resource_type() const {
    return "VectoCharacterData";
}

int32_t VectoCharacterImportPlugin::_get_preset_count() const {
    return 1;
}

godot::String VectoCharacterImportPlugin::_get_preset_name(int32_t /*preset_index*/) const {
    return "Default";
}

godot::TypedArray<godot::Dictionary> VectoCharacterImportPlugin::_get_import_options(const godot::String& /*path*/,
                                                                                    int32_t /*preset_index*/) const {
    return godot::TypedArray<godot::Dictionary>();
}

bool VectoCharacterImportPlugin::_get_option_visibility(const godot::String& /*path*/,
                                                        const godot::StringName& /*option_name*/,
                                                        const godot::Dictionary& /*options*/) const {
    return true;
}

float VectoCharacterImportPlugin::_get_priority() const {
    return 1.0f;
}

int32_t VectoCharacterImportPlugin::_get_import_order() const {
    // After the default order (0) of textures, so pages added together with the
    // character exist as imported textures when the character imports.
    return 1;
}

bool VectoCharacterImportPlugin::_can_import_threaded() const {
    // The import reimports the atlas pages, which must happen on the main thread.
    return false;
}

godot::Error VectoCharacterImportPlugin::_import(const godot::String& source_file, const godot::String& save_path,
                                                 const godot::Dictionary& /*options*/,
                                                 const godot::TypedArray<godot::String>& /*platform_variants*/,
                                                 const godot::TypedArray<godot::String>& /*gen_files*/) const {
    const godot::PackedByteArray bytes = godot::FileAccess::get_file_as_bytes(source_file);
    if (bytes.is_empty()) {
        godot::UtilityFunctions::push_error("Vecto Character: cannot read ", source_file);
        return godot::ERR_FILE_CANT_READ;
    }
    vecto_runtime::Character character;
    godot::String error;
    if (!load_character(bytes, character, error)) {
        godot::UtilityFunctions::push_error("Vecto Character: ", source_file, " is not a valid character: ", error);
        return godot::ERR_INVALID_DATA;
    }

    // Pages are premultiplied in Godot. A straight page is premultiplied by the texture
    // importer; a premultiplied page must not have colour pushed into its transparent
    // texels ("Fix Alpha Border"), which would show as a fringe.
    const bool straight =
        character.info().alpha_mode == static_cast<std::uint32_t>(vecto_runtime::AlphaMode::straight);
    godot::Dictionary texture_options;
    texture_options["process/fix_alpha_border"] = straight;
    texture_options["process/premult_alpha"] = straight;

    // `append_import_external_resource` is not const in the API, but it only asks the
    // editor's file system to import another file.
    auto* self = const_cast<VectoCharacterImportPlugin*>(this);
    const godot::String directory = source_file.get_base_dir();
    godot::TypedArray<godot::Texture2D> pages;
    for (std::uint32_t index = 0; index < character.page_count(); ++index) {
        const std::string_view relative = character.string(character.page(index).path);
        const godot::String page_path = directory.path_join(
            godot::String::utf8(relative.data(), static_cast<std::int64_t>(relative.size())));
        godot::Ref<godot::Texture2D> texture;
        if (godot::FileAccess::file_exists(page_path)) {
            const godot::Error page_error = self->append_import_external_resource(page_path, texture_options, "texture");
            if (page_error == godot::OK) {
                texture = godot::ResourceLoader::get_singleton()->load(page_path, "Texture2D");
            }
        }
        if (texture.is_null()) {
            godot::UtilityFunctions::push_warning("Vecto Character: ", source_file, ": atlas page ", page_path,
                                                  " is missing or did not import; its attachments draw untextured.");
        }
        pages.push_back(texture);
    }

    godot::Ref<VectoCharacterData> data;
    data.instantiate();
    data->set_data(bytes);
    data->set_pages(pages);
    return godot::ResourceSaver::get_singleton()->save(data, save_path + godot::String(".") + _get_save_extension());
}

void VectoCharacterEditorPlugin::_enter_tree() {
    import_plugin_.instantiate();
    add_import_plugin(import_plugin_);

    // Godot's own reload after a reimport (Resource::reload_from_file) left the cached
    // character unchanged in Godot 4.7, so the plugin reloads characters itself.
    godot::EditorFileSystem* file_system = godot::EditorInterface::get_singleton()->get_resource_filesystem();
    const godot::Callable reload = callable_mp(this, &VectoCharacterEditorPlugin::reload_characters);
    file_system->connect("resources_reimported", reload);
    file_system->connect("resources_reload", reload);
}

void VectoCharacterEditorPlugin::_exit_tree() {
    godot::EditorFileSystem* file_system = godot::EditorInterface::get_singleton()->get_resource_filesystem();
    const godot::Callable reload = callable_mp(this, &VectoCharacterEditorPlugin::reload_characters);
    for (const char* signal : {"resources_reimported", "resources_reload"}) {
        if (file_system->is_connected(signal, reload)) {
            file_system->disconnect(signal, reload);
        }
    }
    if (import_plugin_.is_valid()) {
        remove_import_plugin(import_plugin_);
        import_plugin_.unref();
    }
}

void VectoCharacterEditorPlugin::reload_characters(const godot::PackedStringArray& paths) {
    godot::ResourceLoader* loader = godot::ResourceLoader::get_singleton();
    for (std::int64_t index = 0; index < paths.size(); ++index) {
        const godot::String path = paths[index];
        if (!loader->has_cached(path)) {
            continue;
        }
        const godot::Ref<VectoCharacterData> cached = loader->get_cached_ref(path);
        if (cached.is_null()) {
            continue;
        }
        // CACHE_MODE_REPLACE loads into the cached object: its data and pages change,
        // `changed` fires and every node using it redraws.
        loader->load(path, "", godot::ResourceLoader::CACHE_MODE_REPLACE);
    }
}

}  // namespace vecto_godot
