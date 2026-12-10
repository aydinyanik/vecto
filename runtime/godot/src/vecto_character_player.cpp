// GAME-050: the inspector registration of the editor experience, and the Animation Player
// attachment (vecto_character.hpp, the GAME-050 block).
//
// With `animation_player` set, the node gives that AnimationPlayer or AnimationTree its own
// AnimationLibrary of the character's Actions (animation_library.hpp) as the mixer's global
// ("") library, with track paths from the mixer's Root Node to this node, so a child and a
// sibling player both work. It is added on entering the tree (before any _ready, so a player's
// autoplay finds it) and removed on leaving it and around every editor save, so the scene file
// never holds a copy that a reimport would leave stale. A mixer that already has a global
// library of its own gets nothing and the Scene dock shows a configuration warning.
#include "animation_library.hpp"
#include "vecto_character.hpp"

#include <godot_cpp/classes/animation_mixer.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/string_name.hpp>

namespace vecto_godot {

namespace {

constexpr const char* kMixTimeHint = "0,10,0.01,or_greater,suffix:s";

godot::AnimationMixer* mixer_at(const godot::Node& node, const godot::NodePath& path) {
    if (path.is_empty()) {
        return nullptr;
    }
    return godot::Object::cast_to<godot::AnimationMixer>(node.get_node_or_null(path));
}

}  // namespace

void VectoCharacter::bind_editor_properties() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;

    ClassDB::bind_method(D_METHOD("set_animation_player", "path"), &VectoCharacter::set_animation_player);
    ClassDB::bind_method(D_METHOD("get_animation_player"), &VectoCharacter::get_animation_player);
    ClassDB::bind_method(D_METHOD("set_mix_count", "count"), &VectoCharacter::set_mix_count);
    ClassDB::bind_method(D_METHOD("get_mix_count"), &VectoCharacter::get_mix_count);
    ClassDB::bind_method(D_METHOD("set_debug_bones", "enabled"), &VectoCharacter::set_debug_bones);
    ClassDB::bind_method(D_METHOD("get_debug_bones"), &VectoCharacter::get_debug_bones);
    ClassDB::bind_method(D_METHOD("set_debug_bounds", "enabled"), &VectoCharacter::set_debug_bounds);
    ClassDB::bind_method(D_METHOD("get_debug_bounds"), &VectoCharacter::get_debug_bounds);
    ClassDB::bind_method(D_METHOD("set_debug_meshes", "enabled"), &VectoCharacter::set_debug_meshes);
    ClassDB::bind_method(D_METHOD("get_debug_meshes"), &VectoCharacter::get_debug_meshes);
    ClassDB::bind_method(D_METHOD("set_debug_clips", "enabled"), &VectoCharacter::set_debug_clips);
    ClassDB::bind_method(D_METHOD("get_debug_clips"), &VectoCharacter::get_debug_clips);
    ClassDB::bind_method(D_METHOD("set_debug_points", "enabled"), &VectoCharacter::set_debug_points);
    ClassDB::bind_method(D_METHOD("get_debug_points"), &VectoCharacter::get_debug_points);

    ADD_PROPERTY(PropertyInfo(godot::Variant::NODE_PATH, "animation_player", godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES,
                              "AnimationMixer"),
                 "set_animation_player", "get_animation_player");

#ifdef DEBUG_ENABLED
    // Editor only: shown, never stored (no PROPERTY_USAGE_STORAGE); hidden outside the editor
    // by _validate_property and absent from release libraries.
    ClassDB::bind_method(D_METHOD("set_preview_action", "action"), &VectoCharacter::set_preview_action);
    ClassDB::bind_method(D_METHOD("get_preview_action"), &VectoCharacter::get_preview_action);
    ClassDB::bind_method(D_METHOD("set_preview_skin", "skin_name"), &VectoCharacter::set_preview_skin);
    ClassDB::bind_method(D_METHOD("get_preview_skin"), &VectoCharacter::get_preview_skin);
    ClassDB::bind_method(D_METHOD("set_preview_time", "seconds"), &VectoCharacter::set_preview_time);
    ClassDB::bind_method(D_METHOD("get_preview_time"), &VectoCharacter::get_preview_time);
    ClassDB::bind_method(D_METHOD("set_preview_playing", "playing"), &VectoCharacter::set_preview_playing);
    ClassDB::bind_method(D_METHOD("get_preview_playing"), &VectoCharacter::get_preview_playing);
    ClassDB::bind_method(D_METHOD("_get_debug_draw_counts"), &VectoCharacter::_get_debug_draw_counts);
    // For checks: scripts cannot call the virtual _get_configuration_warnings.
    ClassDB::bind_method(D_METHOD("_get_warnings_for_check"), &VectoCharacter::_get_configuration_warnings);

    const uint32_t editor_only = godot::PROPERTY_USAGE_EDITOR;
    ADD_GROUP("Preview", "preview_");
    ADD_PROPERTY(PropertyInfo(godot::Variant::STRING, "preview_action", godot::PROPERTY_HINT_ENUM, "", editor_only),
                 "set_preview_action", "get_preview_action");
    ADD_PROPERTY(PropertyInfo(godot::Variant::STRING, "preview_skin", godot::PROPERTY_HINT_ENUM, "", editor_only),
                 "set_preview_skin", "get_preview_skin");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "preview_time", godot::PROPERTY_HINT_RANGE, "0,1,0.001,suffix:s",
                              editor_only),
                 "set_preview_time", "get_preview_time");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "preview_playing", godot::PROPERTY_HINT_NONE, "", editor_only),
                 "set_preview_playing", "get_preview_playing");
#endif

    ADD_GROUP("Mixing", "");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "default_mix_time", godot::PROPERTY_HINT_RANGE, kMixTimeHint),
                 "set_default_mix_time", "get_default_mix_time");
    // Godot's array editor (as OptionButton's Items): the rows are mix_<i>/from, /to, /time.
    ADD_PROPERTY(PropertyInfo(godot::Variant::INT, "mix_count", godot::PROPERTY_HINT_NONE, "",
                              godot::PROPERTY_USAGE_DEFAULT | godot::PROPERTY_USAGE_ARRAY, "Mix Times,mix_"),
                 "set_mix_count", "get_mix_count");

    ADD_GROUP("Debug", "debug_");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "debug_bones"), "set_debug_bones", "get_debug_bones");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "debug_bounds"), "set_debug_bounds", "get_debug_bounds");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "debug_meshes"), "set_debug_meshes", "get_debug_meshes");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "debug_clips"), "set_debug_clips", "get_debug_clips");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "debug_points"), "set_debug_points", "get_debug_points");
    ADD_GROUP("", "");  // the properties registered after these stay outside the group
}

void VectoCharacter::set_animation_player(const godot::NodePath& path) {
    if (path == animation_player_) {
        return;
    }
    detach_player();
    animation_player_ = path;
    attach_player();
#ifdef DEBUG_ENABLED
    update_configuration_warnings();
#endif
}

godot::NodePath VectoCharacter::get_animation_player() const {
    return animation_player_;
}

void VectoCharacter::attach_player() {
    if (player_mixer_ != 0 || !is_inside_tree()) {
        return;
    }
    godot::AnimationMixer* mixer = mixer_at(*this, animation_player_);
    if (mixer == nullptr || mixer->has_animation_library(godot::StringName())) {
        return;  // not a mixer, or one with a global library of its own: a configuration warning
    }
    const godot::Node* root = mixer->get_node_or_null(mixer->get_root_node());
    if (root == nullptr) {
        return;
    }
    if (player_library_.is_null()) {
        player_library_.instantiate();
    }
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character != nullptr) {
        fill_animation_library(*character, *player_library_.ptr(), godot::String(root->get_path_to(this)));
    } else {
        clear_animation_library(*player_library_.ptr());
    }
    mixer->add_animation_library(godot::StringName(), player_library_);
    player_mixer_ = mixer->get_instance_id();
}

void VectoCharacter::detach_player() {
    if (player_mixer_ == 0) {
        return;
    }
    godot::AnimationMixer* mixer =
        godot::Object::cast_to<godot::AnimationMixer>(godot::ObjectDB::get_instance(player_mixer_));
    player_mixer_ = 0;
    if (mixer != nullptr && mixer->has_animation_library(godot::StringName()) &&
        mixer->get_animation_library(godot::StringName()) == player_library_) {
        mixer->remove_animation_library(godot::StringName());
    }
}

// The character changed (assigned or reimported): the attached library follows its Actions.
void VectoCharacter::refill_player_library() {
    if (player_mixer_ == 0) {
        return;
    }
    detach_player();
    attach_player();
}

#ifdef DEBUG_ENABLED
godot::PackedStringArray VectoCharacter::_get_configuration_warnings() const {
    godot::PackedStringArray warnings;
    append_configuration_warnings(warnings);  // Mix Times rows (vecto_character_mix_table.cpp)
    if (animation_player_.is_empty() || !is_inside_tree()) {
        return warnings;
    }
    const godot::AnimationMixer* mixer = mixer_at(*this, animation_player_);
    if (mixer == nullptr) {
        warnings.push_back("Animation Player must name an AnimationPlayer or AnimationTree.");
    } else if (player_mixer_ != mixer->get_instance_id() && mixer->has_animation_library(godot::StringName())) {
        warnings.push_back("Animation Player already has a global library.");
    } else if (mixer->get_node_or_null(mixer->get_root_node()) == nullptr) {
        warnings.push_back("Animation Player's Root Node does not exist.");
    }
    return warnings;
}
#endif

}  // namespace vecto_godot
