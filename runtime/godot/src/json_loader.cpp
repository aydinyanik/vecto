#include "json_loader.hpp"

#if VECTO_GODOT_JSON

#include "vecto_character_data.hpp"

#include "vecto_runtime_tools/character_data.hpp"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_godot {

namespace {

constexpr const char* kSuffix = ".vchar.json";

bool is_character_json(const godot::String& path) {
    return path.to_lower().ends_with(kSuffix);
}

}  // namespace

godot::PackedStringArray VectoCharacterJsonLoader::_get_recognized_extensions() const {
    godot::PackedStringArray extensions;
    extensions.push_back("json");
    return extensions;
}

bool VectoCharacterJsonLoader::_recognize_path(const godot::String& path, const godot::StringName& /*type*/) const {
    return is_character_json(path);
}

bool VectoCharacterJsonLoader::_handles_type(const godot::StringName& type) const {
    return godot::ClassDB::is_parent_class("VectoCharacterData", type);
}

godot::String VectoCharacterJsonLoader::_get_resource_type(const godot::String& path) const {
    return is_character_json(path) ? godot::String("VectoCharacterData") : godot::String();
}

godot::Variant VectoCharacterJsonLoader::_load(const godot::String& path, const godot::String& /*original_path*/,
                                               bool /*use_sub_threads*/, int32_t cache_mode) const {
    const godot::PackedByteArray text = godot::FileAccess::get_file_as_bytes(path);
    if (text.is_empty()) {
        godot::UtilityFunctions::push_error("Vecto Character: cannot read ", path);
        return godot::Variant(static_cast<int64_t>(godot::ERR_FILE_CANT_READ));
    }
    vecto_runtime::tools::CharacterData character_data;
    std::string error;
    const std::string_view view(reinterpret_cast<const char*>(text.ptr()), static_cast<std::size_t>(text.size()));
    if (!vecto_runtime::tools::read_json(view, character_data, error)) {
        godot::UtilityFunctions::push_error("Vecto Character: ", path, ": ",
                                            godot::String::utf8(error.c_str()));
        return godot::Variant(static_cast<int64_t>(godot::ERR_PARSE_ERROR));
    }
    const std::vector<std::uint8_t> encoded = vecto_runtime::tools::encode_binary(character_data);
    godot::PackedByteArray bytes;
    bytes.resize(static_cast<std::int64_t>(encoded.size()));
    std::memcpy(bytes.ptrw(), encoded.data(), encoded.size());

    // Records are validated by loading the encoded form (read_json checks syntax and
    // references only).
    vecto_runtime::Character character;
    godot::String load_error;
    if (!load_character(bytes, character, load_error)) {
        godot::UtilityFunctions::push_error("Vecto Character: ", path, " is not a valid character: ", load_error);
        return godot::Variant(static_cast<int64_t>(godot::ERR_INVALID_DATA));
    }

    const godot::String directory = path.get_base_dir();
    godot::TypedArray<godot::Texture2D> pages;
    for (std::uint32_t index = 0; index < character.page_count(); ++index) {
        const std::string_view relative = character.string(character.page(index).path);
        const godot::String page_path = directory.path_join(
            godot::String::utf8(relative.data(), static_cast<std::int64_t>(relative.size())));
        const godot::Ref<godot::Texture2D> texture = godot::ResourceLoader::get_singleton()->load(page_path, "Texture2D");
        if (texture.is_null()) {
            godot::UtilityFunctions::push_warning("Vecto Character: ", path, ": atlas page ", page_path,
                                                  " did not load; its attachments draw untextured.");
        }
        pages.push_back(texture);
    }

    // A replacing load (the editor's live update) refreshes the resource already in use,
    // so the nodes holding it follow; otherwise a new resource is made.
    godot::Ref<VectoCharacterData> data;
    const bool replace = cache_mode == godot::ResourceLoader::CACHE_MODE_REPLACE ||
                         cache_mode == godot::ResourceLoader::CACHE_MODE_REPLACE_DEEP;
    if (replace && godot::ResourceLoader::get_singleton()->has_cached(path)) {
        data = godot::ResourceLoader::get_singleton()->get_cached_ref(path);
    }
    if (data.is_null()) {
        data.instantiate();
    }
    data->set_data(bytes);
    data->set_pages(pages);
    return data;
}

}  // namespace vecto_godot

#endif  // VECTO_GODOT_JSON
