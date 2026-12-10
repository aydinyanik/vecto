// GDExtension entry point for the Vecto Character addon.
#include "import_plugin.hpp"
#include "json_loader.hpp"
#include "vecto_bone_follower.hpp"  // GAME-034
#include "vecto_character.hpp"
#include "vecto_character_data.hpp"

#include <gdextension_interface.h>

#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

namespace {

#if VECTO_GODOT_JSON
godot::Ref<vecto_godot::VectoCharacterJsonLoader>& json_loader() {
    static godot::Ref<vecto_godot::VectoCharacterJsonLoader> loader;
    return loader;
}
#endif

void initialize_vecto_character(godot::ModuleInitializationLevel level) {
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        GDREGISTER_CLASS(vecto_godot::VectoCharacterData);
        GDREGISTER_CLASS(vecto_godot::VectoCharacter);
        GDREGISTER_CLASS(vecto_godot::VectoBoneFollower);  // GAME-034
#if VECTO_GODOT_JSON
        GDREGISTER_INTERNAL_CLASS(vecto_godot::VectoCharacterJsonLoader);
        json_loader().instantiate();
        // In front of Godot's own JSON loader, which would otherwise take .vchar.json.
        godot::ResourceLoader::get_singleton()->add_resource_format_loader(json_loader(), true);
#endif
    } else if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) {
        GDREGISTER_INTERNAL_CLASS(vecto_godot::VectoCharacterImportPlugin);
        GDREGISTER_INTERNAL_CLASS(vecto_godot::VectoCharacterEditorPlugin);
        // Created by the editor with its other plugins, before the first file system
        // scan, so .vchar files import on the first editor start.
        godot::EditorPlugins::add_by_type<vecto_godot::VectoCharacterEditorPlugin>();
    }
}

void uninitialize_vecto_character(godot::ModuleInitializationLevel level) {
    if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) {
        godot::EditorPlugins::remove_by_type<vecto_godot::VectoCharacterEditorPlugin>();
    } else if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
#if VECTO_GODOT_JSON
        if (json_loader().is_valid()) {
            godot::ResourceLoader::get_singleton()->remove_resource_format_loader(json_loader());
            json_loader().unref();
        }
#endif
    }
}

}  // namespace

extern "C" {

// Named by entry_symbol in vecto_character.gdextension. On iOS the library is linked
// statically into the game, so this name must be unique across all extensions.
GDExtensionBool GDE_EXPORT vecto_character_library_init(GDExtensionInterfaceGetProcAddress get_proc_address,
                                                        GDExtensionClassLibraryPtr library,
                                                        GDExtensionInitialization* initialization) {
    godot::GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
    init.register_initializer(initialize_vecto_character);
    init.register_terminator(uninitialize_vecto_character);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}

}  // extern "C"
