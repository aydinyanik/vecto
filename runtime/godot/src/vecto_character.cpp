#include "vecto_character.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/property_info.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string>

namespace vecto_godot {

namespace {

using godot::RenderingServer;
using vecto_runtime::BlendMode;

// Canvas materials. Atlas pages are premultiplied in Godot (the import plugin imports
// straight pages with premultiplication); the vertex tint (slot color times attachment
// color, times the node's modulate) is straight, so it is premultiplied here. Each blend
// mode turns the premultiplied color `p` into what its fixed-function blend needs.
constexpr const char* kShaderNormal = R"(shader_type canvas_item;
render_mode blend_premul_alpha, unshaded;

varying vec4 tint;

void vertex() {
	tint = COLOR;
}

void fragment() {
	COLOR = texture(TEXTURE, UV) * vec4(tint.rgb * tint.a, tint.a);
}
)";

// Additive: dst + p (the blend multiplies by the output alpha, which is 1).
constexpr const char* kShaderAdd = R"(shader_type canvas_item;
render_mode blend_add, unshaded;

varying vec4 tint;

void vertex() {
	tint = COLOR;
}

void fragment() {
	vec4 p = texture(TEXTURE, UV) * vec4(tint.rgb * tint.a, tint.a);
	COLOR = vec4(p.rgb, 1.0);
}
)";

// Multiply: dst * (p + 1 - p.a), which leaves dst unchanged where nothing is drawn.
constexpr const char* kShaderMultiply = R"(shader_type canvas_item;
render_mode blend_mul, unshaded;

varying vec4 tint;

void vertex() {
	tint = COLOR;
}

void fragment() {
	vec4 p = texture(TEXTURE, UV) * vec4(tint.rgb * tint.a, tint.a);
	COLOR = vec4(p.rgb + vec3(1.0 - p.a), 1.0);
}
)";

// Screen: dst + p - p * dst per channel. A single blend factor cannot express it, so it
// reads the screen texture and writes the result.
constexpr const char* kShaderScreen = R"(shader_type canvas_item;
render_mode blend_disabled, unshaded;

uniform sampler2D screen_texture : hint_screen_texture, filter_nearest;

varying vec4 tint;

void vertex() {
	tint = COLOR;
}

void fragment() {
	vec4 p = texture(TEXTURE, UV) * vec4(tint.rgb * tint.a, tint.a);
	vec4 dst = texture(screen_texture, SCREEN_UV);
	COLOR = vec4(dst.rgb + p.rgb - p.rgb * dst.rgb, dst.a + p.a - p.a * dst.a);
}
)";

const char* shader_code(BlendMode blend) {
    switch (blend) {
        case BlendMode::add:
            return kShaderAdd;
        case BlendMode::multiply:
            return kShaderMultiply;
        case BlendMode::screen:
            return kShaderScreen;
        case BlendMode::normal:
            break;
    }
    return kShaderNormal;
}

// 2D positions in the vertex buffer, UV and color in the attribute buffer, 32-bit
// indices; both buffers are rewritten in place.
std::uint64_t surface_format() {
    return static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_VERTEX) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_TEX_UV) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_COLOR) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_INDEX) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_2D_VERTICES) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_DYNAMIC_UPDATE);
}

std::uint8_t unorm8(float value) {
    const float clamped = std::clamp(value, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

std::string to_utf8(const godot::String& text) {
    const godot::CharString utf8 = text.utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

}  // namespace

void VectoCharacter::_bind_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;

    ClassDB::bind_method(D_METHOD("set_character", "character"), &VectoCharacter::set_character);
    ClassDB::bind_method(D_METHOD("get_character"), &VectoCharacter::get_character);
    ClassDB::bind_method(D_METHOD("set_action", "action"), &VectoCharacter::set_action);
    ClassDB::bind_method(D_METHOD("get_action"), &VectoCharacter::get_action);
    ClassDB::bind_method(D_METHOD("set_time", "seconds"), &VectoCharacter::set_time);
    ClassDB::bind_method(D_METHOD("get_time"), &VectoCharacter::get_time);
    ClassDB::bind_method(D_METHOD("set_speed", "speed"), &VectoCharacter::set_speed);
    ClassDB::bind_method(D_METHOD("get_speed"), &VectoCharacter::get_speed);
    // GAME-030: play takes an optional track and mix time.
    ClassDB::bind_method(D_METHOD("play", "action", "track", "mix"), &VectoCharacter::play, DEFVAL(godot::String()),
                         DEFVAL(0), DEFVAL(-1.0));
    ClassDB::bind_method(D_METHOD("stop"), &VectoCharacter::stop);
    ClassDB::bind_method(D_METHOD("is_playing"), &VectoCharacter::is_playing);
    ClassDB::bind_method(D_METHOD("get_pose_bounds", "space"), &VectoCharacter::get_pose_bounds,
                         DEFVAL(SPACE_NODE));  // GAME-052: space
    ClassDB::bind_method(D_METHOD("get_character_node_transform", "node_name"),
                         &VectoCharacter::get_character_node_transform);

    // GAME-052: the main properties and Deformation are registered first, so the inspector
    // shows them at the top, above the groups (Secondary Motion, Flip, Level of Detail).
    ADD_PROPERTY(PropertyInfo(godot::Variant::OBJECT, "character", godot::PROPERTY_HINT_RESOURCE_TYPE,
                              "VectoCharacterData"),
                 "set_character", "get_character");
    // GAME-050: Action and Skin are drop-downs of the character's names (_validate_property);
    // the scene saves the starting state: Action, Skin, Playing and Time.
    ClassDB::bind_method(D_METHOD("_set_skin_property", "skin_name"), &VectoCharacter::_set_skin_property);
    ClassDB::bind_method(D_METHOD("_get_skin_property"), &VectoCharacter::_get_skin_property);
    ClassDB::bind_method(D_METHOD("set_playing", "playing"), &VectoCharacter::set_playing);
    ADD_PROPERTY(PropertyInfo(godot::Variant::STRING, "action", godot::PROPERTY_HINT_ENUM, ""),
                 "set_action", "get_action");
    ADD_PROPERTY(PropertyInfo(godot::Variant::STRING, "skin", godot::PROPERTY_HINT_ENUM, ""),
                 "_set_skin_property", "_get_skin_property");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "playing"), "set_playing", "is_playing");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "time", godot::PROPERTY_HINT_RANGE,
                              "0,10,0.001,or_greater,suffix:s"),
                 "set_time", "get_time");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "speed", godot::PROPERTY_HINT_RANGE,
                              "-4,4,0.01,or_less,or_greater"),
                 "set_speed", "get_speed");
    // GAME-013: the data set of meshes exported with Deformation Both.
    bind_deformation_methods();
    bind_atlas_methods();  // GAME-044 (GAME-050: registered with the main properties)
    // GAME-030: the mixer methods (GAME-050: before the Mixing group, which uses them).
    bind_mixer_methods();
    // GAME-050: Animation Player, then the Preview, Mixing and Debug groups.
    bind_editor_properties();

    bind_target_methods();  // GAME-020
    bind_secondary_methods();  // GAME-021
    bind_control_methods();  // GAME-022
    // GAME-031: the event signal and threshold.
    bind_event_methods();
    // GAME-051: driven by an AnimationPlayer or AnimationTree.
    bind_driven_methods();
    bind_order_methods();  // GAME-012
    bind_skin_methods();  // GAME-032
    // GAME-052: queries, set_bone, flip and level of detail.
    bind_query_methods();
    bind_bone_methods();
    bind_lod_methods();
    bind_point_methods();  // GAME-034: bounds, clips and attach points
}

void VectoCharacter::_validate_property(godot::PropertyInfo& p_property) const {
#ifdef DEBUG_ENABLED
    validate_editor_property(p_property);  // GAME-050: the Preview group, only in the editor
#endif
    if (character_.is_null()) {
        return;
    }
    // GAME-050: strict drop-downs; a stored name the file no longer has stays listed.
    if (p_property.name == godot::StringName("action")) {
        p_property.hint_string = choice_hint(character_->get_action_names(), action_);
    } else if (p_property.name == godot::StringName("skin")) {
        p_property.hint_string = choice_hint(skin_set_names(), _get_skin_property());
    } else if (p_property.name == godot::StringName("time")) {
        // GAME-050: 0 to the Action's length.
        const double length = action_length(action_);
        if (length >= 0.0) {
            p_property.hint_string = godot::String("0,") + godot::String::num(length) + godot::String(",0.001,suffix:s");
        }
    }
}

void VectoCharacter::_notification(int p_what) {
    switch (p_what) {
        case NOTIFICATION_ENTER_TREE: {
            // GAME-050: before any _ready, so a sibling AnimationPlayer's autoplay finds the Actions.
            attach_player();
            upload();
            update_processing();
        } break;

        // GAME-050: the Animation Player's library is never saved into the scene.
        case NOTIFICATION_EXIT_TREE:
        case NOTIFICATION_EDITOR_PRE_SAVE: {
            detach_player();
        } break;

        case NOTIFICATION_EDITOR_POST_SAVE: {
            attach_player();
        } break;

        case NOTIFICATION_INTERNAL_PROCESS: {
            // GAME-052: whether this frame poses (update rate, off-screen pause); draws on scope exit.
            const LodFrame lod_frame(*this, get_process_delta_time());
            // GAME-021: secondary motion steps with the frame time and the node's placement,
            // also while no action plays.
            const bool secondary = step_secondary_motion(get_process_delta_time());
#ifdef DEBUG_ENABLED
            // GAME-050: in the editor only the Preview plays; `playing` waits for the game.
            if (editor_process(get_process_delta_time(), secondary)) {
                break;
            }
#endif
            if (!playing_ || !ensure_instance()) {
                if (secondary) {
                    upload();  // GAME-021
                }
                break;
            }
            // GAME-030: in mixer mode the mixer advances its tracks, queues and crossfades.
            if (mixer_active()) {
                instance_->mixer().advance(get_process_delta_time() * speed_);
                pose_current_ = false;
                upload();
                emit_events();  // GAME-031
                break;
            }
            const double from = time_;  // GAME-031
            time_ += get_process_delta_time() * speed_;
            fire_single_events(from, time_);  // GAME-031: before a one-shot clamps at its end
            const std::uint32_t action = instance_->action_index();
            if (action != vecto_runtime::kNone) {
                // A one-shot action stops at its end (or its start when playing backwards).
                const vecto_runtime::ActionRecord record = instance_->character().action(action);
                const double end = static_cast<double>(record.duration) / static_cast<double>(record.frame_rate);
                const bool past_end = speed_ >= 0.0 ? time_ >= end : time_ <= 0.0;
                if (record.loop == 0 && past_end) {
                    time_ = std::clamp(time_, 0.0, end);
                    playing_ = false;
                    update_processing();
                }
            }
            pose_current_ = false;
            upload();
            emit_events();  // GAME-031
        } break;

        case NOTIFICATION_PREDELETE: {
            free_render();
            free_debug_draw();  // GAME-050
        } break;

        default:
            break;
    }
}

void VectoCharacter::set_character(const godot::Ref<VectoCharacterData>& character) {
    if (character == character_) {
        return;
    }
    const godot::Callable changed = callable_mp(this, &VectoCharacter::on_character_changed);
    if (character_.is_valid() && character_->is_connected("changed", changed)) {
        character_->disconnect("changed", changed);
    }
    character_ = character;
    if (character_.is_valid()) {
        character_->connect("changed", changed);
    }
    on_character_changed();
}

godot::Ref<VectoCharacterData> VectoCharacter::get_character() const {
    return character_;
}

void VectoCharacter::set_action(const godot::String& action) {
    // GAME-030: setting the action returns from the mixer to single-action playback.
    leave_mixer();
    leave_driven();  // GAME-051
#ifdef DEBUG_ENABLED
    end_preview();  // GAME-050: the viewport shows what was just picked
#endif
    if (action == action_) {
        return;
    }
    action_ = action;
    time_ = 0.0;
    if (instance_) {
        apply_action();
    }
    pose_current_ = false;
    upload();
#ifdef DEBUG_ENABLED
    notify_property_list_changed();  // GAME-050: the range of `time` follows the Action
#endif
}

godot::String VectoCharacter::get_action() const {
    // GAME-030: in mixer mode, track 0's action.
    if (mixer_active()) {
        return get_track_action(0);
    }
    return action_;
}

void VectoCharacter::set_time(double seconds) {
#ifdef DEBUG_ENABLED
    end_preview();  // GAME-050
#endif
    // GAME-061: the time it already shows, in single-action playback, changes nothing.
    if (seconds == time_ && pose_current_ && !mixer_active() && !driven_.active) {
        return;
    }
    // GAME-030: setting the time returns from the mixer to single-action playback.
    leave_mixer();
    leave_driven();  // GAME-051
    time_ = seconds;
    pose_current_ = false;
    upload();
}

double VectoCharacter::get_time() const {
    // GAME-030: in mixer mode, track 0's time.
    if (mixer_active()) {
        return get_track_time(0);
    }
    return time_;
}

void VectoCharacter::set_speed(double speed) {
    speed_ = speed;
}

double VectoCharacter::get_speed() const {
    return speed_;
}

void VectoCharacter::play(const godot::String& action, int track, double mix) {
    leave_driven();  // GAME-051: play() takes the pose back from an AnimationPlayer
    // GAME-050: with Mix Times or a Default Mix Time, a plain play() also goes through the
    // mixer, so changes of Action crossfade; the Action already showing continues.
    const bool table = track == 0 && mix < 0.0 && mix_table_in_use();
    if (table && (action.is_empty() || action == get_action())) {
        playing_ = true;
        update_processing();
        return;
    }
    // GAME-030: a track, a mix time or mixer mode plays through the mixer.
    if (track != 0 || mix >= 0.0 || mixer_active() || table /* GAME-050 */) {
        play_mixed(action, track, mix);
        return;
    }
    if (!action.is_empty()) {
        set_action(action);
    }
    playing_ = true;
    update_processing();
}

// GAME-050: the `playing` property. On is play() with the Action showing; off pauses where it is.
void VectoCharacter::set_playing(bool playing) {
    if (playing == playing_) {
        return;
    }
    if (playing) {
        play(godot::String());
        return;
    }
    playing_ = false;
    update_processing();
}

void VectoCharacter::stop() {
    playing_ = false;
    update_processing();
    set_time(0.0);
}

bool VectoCharacter::is_playing() const {
    return playing_;
}

godot::Rect2 VectoCharacter::get_pose_bounds(int space) {
    if (!evaluate()) {
        return godot::Rect2();
    }
    const Bounds bounds = pose_bounds(pose_);
    if (bounds.empty) {
        return godot::Rect2();
    }
    const godot::Rect2 rect(bounds.min_x, bounds.min_y, bounds.max_x - bounds.min_x, bounds.max_y - bounds.min_y);
    // GAME-052: in the requested space.
    return space == SPACE_CHARACTER ? rect : character_to_space(space).xform(rect);
}

godot::Transform2D VectoCharacter::get_character_node_transform(const godot::String& node_name) {
    if (!evaluate()) {
        return godot::Transform2D();
    }
    const std::uint32_t node = instance_->character().find_node(to_utf8(node_name));
    if (node == vecto_runtime::kNone) {
        return godot::Transform2D();
    }
    const vecto_runtime::Affine& world = pose_.world()[node];
    return godot::Transform2D(godot::Vector2(world.a, world.b), godot::Vector2(world.c, world.d),
                              godot::Vector2(world.tx, world.ty));
}

void VectoCharacter::on_character_changed() {
    pose_current_ = false;
    instance_.reset();
    driven_.reset();  // GAME-051: the Actions may have changed
    free_render();
    upload();
    update_processing();
    refill_player_library();  // GAME-050: the Animation Player follows the new Actions
#ifdef DEBUG_ENABLED
    update_configuration_warnings();  // GAME-050: Mix Times rows may name missing Actions
#endif
    notify_property_list_changed();
}

bool VectoCharacter::ensure_instance() {
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        instance_.reset();
        return false;
    }
    if (instance_ && revision_ == character_->revision()) {
        return true;
    }
    // The resource's bytes changed (for example a reimport) without the signal reaching
    // this node yet: the old instance borrows freed data and must not be used.
    instance_ = std::make_unique<vecto_runtime::Instance>(*character);
    // GAME-030: a new instance starts with an empty mixer, in single-action playback.
    mixing_ = false;
    instance_->mixer().set_event_threshold(event_threshold_);  // GAME-031
    instance_->set_deformation(static_cast<vecto_runtime::Deformation>(deformation_));  // GAME-013
    apply_mix_table();  // GAME-050: Default Mix Time and Mix Times; a new instance's mixer is empty
    driven_.dirty = true;  // GAME-051: the new instance's mixer has no driven layers yet
    revision_ = character_->revision();
    layout_ = build_mesh_layout(*character);
    split_runs_at_meshes(layout_, *character);  // GAME-010: meshes draw between runs
    split_runs_at_clips(layout_, *character);   // GAME-034: one clip per run
    if (character->draw_order_count() > 0) {
        split_runs_per_slot(layout_, *character);  // GAME-035: each slot its own canvas item
    }
    reach_ = reach_bounds(*instance_, pose_);
    apply_action();
    // GAME-020: targets game code set, and culling bounds a moved target cannot leave.
    widen_reach_for_targets();
    give_targets();
    give_controls();  // GAME-022: controls game code set
    give_skins();  // GAME-032: skins, attachments and slot colors game code set
    lod_new_instance();  // GAME-052: bone overrides; no pose of this instance yet
    // GAME-021: settings and placement; the poses above (culling bounds) must not count as its start.
    start_secondary_motion();
    pose_current_ = false;
    return true;
}

void VectoCharacter::apply_action() {
    if (action_.is_empty()) {
        instance_->set_action_index(vecto_runtime::kNone);
    } else if (!instance_->set_action(to_utf8(action_))) {
        godot::UtilityFunctions::push_warning("VectoCharacter: the character has no action named '", action_,
                                              "'; showing the setup pose.");
    }
#ifdef DEBUG_ENABLED
    apply_preview_action();  // GAME-050: the editor Preview's Action replaces what the viewport shows
#endif
}

bool VectoCharacter::evaluate() {
    if (!ensure_instance()) {
        return false;
    }
    apply_driven();  // GAME-051
    if (lod_holds_pose()) {
        return true;  // GAME-052: between update frames, queries read the drawn pose
    }
    if (!pose_current_) {
        instance_->set_time(shown_time());  // GAME-050: the Preview Time in the editor
        instance_->pose(pose_);
        pose_current_ = true;
        lod_counted_pose();  // GAME-052
    }
    return true;
}

void VectoCharacter::build_render() {
    free_render();
    if (!is_inside_tree() || !ensure_instance()) {
        return;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return;
    }
    const vecto_runtime::Character& character = instance_->character();
    const godot::TypedArray<godot::Texture2D> pages = atlas_pages(character_->get_pages());  // GAME-044
    const godot::BitField<RenderingServer::ArrayFormat> format(surface_format());
    const godot::BitField<RenderingServer::ArrayFormat> flags(
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_2D_VERTICES) |
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_DYNAMIC_UPDATE));

    // Culling bounds cover every authored pose, with a margin for motion between frames.
    godot::AABB aabb;
    if (!reach_.empty) {
        const float width = reach_.max_x - reach_.min_x;
        const float height = reach_.max_y - reach_.min_y;
        const float margin = 0.1f * std::max(width, height) + 1.0f;
        aabb = godot::AABB(godot::Vector3(reach_.min_x - margin, reach_.min_y - margin, 0.0f),
                           godot::Vector3(width + 2.0f * margin, height + 2.0f * margin, 0.0f));
    }

    runs_.reserve(layout_.runs.size());
    for (std::size_t index = 0; index < layout_.runs.size(); ++index) {
        const MeshRun& run = layout_.runs[index];
        const auto vertex_count = static_cast<std::int64_t>(run.quad_count) * 4;
        RunRender render;
        render.vertex_stride = server->mesh_surface_get_format_vertex_stride(format, static_cast<int>(vertex_count));
        render.position_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                        RenderingServer::ARRAY_VERTEX);
        render.attribute_stride =
            server->mesh_surface_get_format_attribute_stride(format, static_cast<int>(vertex_count));
        render.uv_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                  RenderingServer::ARRAY_TEX_UV);
        render.color_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                     RenderingServer::ARRAY_COLOR);
        if (render.vertex_stride < render.position_offset + 2 * sizeof(float) ||
            render.attribute_stride < render.uv_offset + 2 * sizeof(float) ||
            render.attribute_stride < render.color_offset + 4) {
            godot::UtilityFunctions::push_error("VectoCharacter: unexpected vertex layout; drawing disabled.");
            free_render();
            return;
        }
        render.vertex_bytes.resize(render.vertex_stride * vertex_count);
        render.attribute_bytes.resize(render.attribute_stride * vertex_count);

        godot::PackedVector2Array positions;
        positions.resize(vertex_count);
        godot::PackedVector2Array uvs;
        uvs.resize(vertex_count);
        godot::PackedColorArray colors;
        colors.resize(vertex_count);
        godot::PackedInt32Array indices;
        indices.resize(static_cast<std::int64_t>(run.quad_count) * 6);
        const std::int32_t pattern[6] = {0, 1, 2, 0, 2, 3};
        for (std::int64_t quad = 0; quad < static_cast<std::int64_t>(run.quad_count); ++quad) {
            for (std::int64_t corner = 0; corner < 6; ++corner) {
                indices.set(quad * 6 + corner, static_cast<std::int32_t>(quad * 4) + pattern[corner]);
            }
        }
        godot::Array arrays;
        arrays.resize(RenderingServer::ARRAY_MAX);
        arrays[RenderingServer::ARRAY_VERTEX] = positions;
        arrays[RenderingServer::ARRAY_TEX_UV] = uvs;
        arrays[RenderingServer::ARRAY_COLOR] = colors;
        arrays[RenderingServer::ARRAY_INDEX] = indices;

        render.mesh = server->mesh_create();
        server->mesh_add_surface_from_arrays(render.mesh, RenderingServer::PRIMITIVE_TRIANGLES, arrays,
                                             godot::Array(), godot::Dictionary(), flags);
        server->mesh_set_custom_aabb(render.mesh, aabb);

        godot::RID& shader = shaders_[static_cast<std::size_t>(run.blend)];
        if (!shader.is_valid()) {
            shader = server->shader_create();
            server->shader_set_code(shader, shader_code(run.blend));
        }
        render.material = server->material_create();
        server->material_set_shader(render.material, shader);

        godot::RID texture;
        if (run.page < static_cast<std::uint32_t>(pages.size())) {
            const godot::Ref<godot::Texture2D> page = pages[static_cast<std::int64_t>(run.page)];
            if (page.is_valid()) {
                texture = page->get_rid();
            }
        }
        if (!texture.is_valid()) {
            godot::UtilityFunctions::push_warning("VectoCharacter: atlas page ", run.page,
                                                  " has no texture; its attachments draw untextured.");
        }
        const bool nearest = character.page(run.page).filter ==
                             static_cast<std::uint32_t>(vecto_runtime::TextureFilter::nearest);

        // Child canvas items draw in the order they are created; the draw index makes
        // the back-to-front order explicit.
        render.item = server->canvas_item_create();
        server->canvas_item_set_parent(render.item, get_canvas_item());
        server->canvas_item_set_draw_index(render.item, static_cast<int>(index));
        server->canvas_item_set_material(render.item, render.material);
        server->canvas_item_set_default_texture_filter(
            render.item, nearest ? RenderingServer::CANVAS_ITEM_TEXTURE_FILTER_NEAREST
                                 : RenderingServer::CANVAS_ITEM_TEXTURE_FILTER_LINEAR);
        server->canvas_item_set_default_texture_repeat(render.item,
                                                       RenderingServer::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        server->canvas_item_add_mesh(render.item, render.mesh, godot::Transform2D(),
                                     godot::Color(1.0f, 1.0f, 1.0f, 1.0f), texture);
        runs_.push_back(render);
    }
    // GAME-010: mesh attachments, and the draw order of runs and meshes by slot.
    {
        std::vector<godot::RID> run_items;
        for (const RunRender& run : runs_) {
            run_items.push_back(run.item);
        }
        if (!meshes_.build(character, layout_, run_items, get_canvas_item(), pages, shaders_, shader_code, aabb)) {
            free_render();
            return;
        }
        // GAME-035: the items of each slot, whose draw indices follow the Draw Order.
        if (character.draw_order_count() > 0) {
            std::vector<std::pair<std::uint32_t, godot::RID>> items;
            for (std::size_t run = 0; run < runs_.size(); ++run) {
                items.emplace_back(layout_.quads[layout_.runs[run].first_quad].slot, runs_[run].item);
            }
            meshes_.slot_items(items);
            draw_order_render_.build(std::move(items), character.slot_count());
        }
    }
    // GAME-034: clipped runs and meshes draw through their blend mode's clip shader.
    {
        std::vector<godot::RID> run_materials;
        for (const RunRender& run : runs_) {
            run_materials.push_back(run.material);
        }
        clips_.build(character, layout_, run_materials, meshes_, shader_code);
    }
    quad_vertices_.assign(layout_.quads.size() * 4, vecto_runtime::Vertex{});
    render_built_ = true;
    render_revision_ = revision_;
    lod_apply_render();  // GAME-052: flip, culling bounds, visibility notifier
}

void VectoCharacter::free_render() {
    meshes_.free();  // GAME-010: mesh items, before the shaders they use
    draw_order_render_.clear();  // GAME-035
    // Instances the editor creates only to inspect the class never entered a tree and
    // own nothing; they must not touch the RenderingServer.
    bool owns = false;
    for (const RunRender& run : runs_) {
        owns = owns || run.item.is_valid() || run.mesh.is_valid() || run.material.is_valid();
    }
    for (const godot::RID& shader : shaders_) {
        owns = owns || shader.is_valid();
    }
    render_built_ = false;
    if (!owns) {
        runs_.clear();
        clips_.free();  // GAME-034
        return;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    if (server != nullptr) {
        for (RunRender& run : runs_) {
            for (godot::RID* rid : {&run.item, &run.mesh, &run.material}) {
                if (rid->is_valid()) {
                    server->free_rid(*rid);
                }
            }
        }
        for (godot::RID& shader : shaders_) {
            if (shader.is_valid()) {
                server->free_rid(shader);
            }
        }
    }
    runs_.clear();
    shaders_ = {};
    clips_.free();  // GAME-034: the clip shaders, after the materials that used them
}

void VectoCharacter::upload() {
    if (!is_inside_tree() || !ensure_instance()) {
        return;
    }
    if (lod_defers_upload()) {
        return;  // GAME-052: drawn by the next update frame
    }
    const bool rebuilt = !render_built_ || render_revision_ != revision_;  // GAME-061
    if (!render_built_ || render_revision_ != revision_) {
        build_render();
    }
    if (!render_built_ || (runs_.empty() && meshes_.empty()) /* GAME-010 */ || !evaluate()) {
        return;
    }
    // GAME-061: the runtime wrote no new output since the last upload (nothing changed): the
    // buffers already hold it.
    if (!rebuilt && uploaded_output_ != 0 && uploaded_output_ == pose_.output_stamp()) {
        return;
    }
    uploaded_output_ = pose_.output_stamp();  // GAME-061
    ++upload_count_;                          // GAME-061
    meshes_.upload(pose_);  // GAME-010
    clips_.upload(*instance_);  // GAME-034: each clip's frame of this pose
    draw_order_render_.apply(instance_->slot_order());  // GAME-035: only when the order changed
    fill_quads(layout_, pose_, quad_vertices_);
    RenderingServer* server = RenderingServer::get_singleton();
    for (std::size_t index = 0; index < runs_.size(); ++index) {
        const MeshRun& run = layout_.runs[index];
        RunRender& render = runs_[index];
        std::uint8_t* positions = render.vertex_bytes.ptrw();
        std::uint8_t* attributes = render.attribute_bytes.ptrw();
        const std::size_t vertex_count = static_cast<std::size_t>(run.quad_count) * 4;
        for (std::size_t vertex = 0; vertex < vertex_count; ++vertex) {
            const vecto_runtime::Vertex& source = quad_vertices_[static_cast<std::size_t>(run.first_quad) * 4 + vertex];
            const float position[2] = {source.x, source.y};
            const float uv[2] = {source.u, source.v};
            const std::uint8_t color[4] = {unorm8(source.r), unorm8(source.g), unorm8(source.b), unorm8(source.a)};
            std::memcpy(positions + vertex * render.vertex_stride + render.position_offset, position,
                        sizeof(position));
            std::uint8_t* attribute = attributes + vertex * render.attribute_stride;
            std::memcpy(attribute + render.uv_offset, uv, sizeof(uv));
            std::memcpy(attribute + render.color_offset, color, sizeof(color));
        }
        server->mesh_surface_update_vertex_region(render.mesh, 0, 0, render.vertex_bytes);
        server->mesh_surface_update_attribute_region(render.mesh, 0, 0, render.attribute_bytes);
    }
    lod_grow_culling();  // GAME-052: the culling bounds hold every drawn pose
    refresh_debug_draw();  // GAME-050
}

void VectoCharacter::update_processing() {
    bool editor = false;  // GAME-050: the Preview plays in the editor
#ifdef DEBUG_ENABLED
    editor = editor_wants_process();
#endif
    set_process_internal((playing_ || has_secondary_motion() /* GAME-021 */ || lod_dirty_ /* GAME-052 */ || editor) &&
                         is_inside_tree() && character_.is_valid());
}

}  // namespace vecto_godot
