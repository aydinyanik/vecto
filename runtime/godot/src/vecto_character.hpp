// VectoCharacter: the Godot node that draws and plays a Vecto character.
//
// Drawing (see character_mesh.hpp for the layout):
//
//   * one child canvas item per run of quads that share an atlas page and a blend mode,
//     in draw order, each with its blend mode's premultiplied-alpha material and the
//     page's texture filter;
//   * one RenderingServer mesh per run with 2D vertex positions, created once with the
//     dynamic-update flag. Each pose rewrites the vertex buffer (positions) and the
//     attribute buffer (UVs and tint) in place; indices never change.
//
// The runtime core poses the character in character space (X right, Y down, document
// units), which maps one to one onto the node's local space.
#pragma once

#include "character_mesh.hpp"
#include "clip_render.hpp"  // GAME-034
#include "driven_layers.hpp"  // GAME-051
#include "mesh_render.hpp"  // GAME-010
#include "draw_order_render.hpp"  // GAME-035
#include "vecto_character_data.hpp"

#include "vecto_runtime/instance.hpp"

#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/core/property_info.hpp>  // GAME-051
#include <godot_cpp/templates/list.hpp>  // GAME-051
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/dictionary.hpp>  // GAME-022
#include <godot_cpp/variant/packed_string_array.hpp>  // GAME-020
#include <godot_cpp/variant/color.hpp>  // GAME-032
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform2d.hpp>
#include <godot_cpp/variant/array.hpp>  // GAME-052
#include <godot_cpp/variant/dictionary.hpp>  // GAME-052
#include <godot_cpp/variant/variant.hpp>  // GAME-052
#include <godot_cpp/classes/animation_library.hpp>  // GAME-050
#include <godot_cpp/variant/node_path.hpp>  // GAME-050

#include <array>
#include <cstdint>
#include <memory>
#include <string>  // GAME-020
#include <utility>  // GAME-032
#include <vector>

namespace vecto_godot {

class VectoCharacter : public godot::Node2D {
    GDCLASS(VectoCharacter, godot::Node2D)

public:
    VectoCharacter() = default;
    ~VectoCharacter() override = default;

    void set_character(const godot::Ref<VectoCharacterData>& character);
    godot::Ref<VectoCharacterData> get_character() const;

    // Name of the action; empty shows the setup pose. Changing it rewinds.
    void set_action(const godot::String& action);
    godot::String get_action() const;

    // Play position in seconds from the start of the action.
    void set_time(double seconds);
    double get_time() const;

    // Playback rate; 1 is the authored speed.
    void set_speed(double speed);
    double get_speed() const;

    // Starts playing `action` (the current action when empty). Another action starts
    // from its beginning; the action already playing continues.
    // GAME-030: with a track other than 0, a mix time of 0 or more, or while the mixer is
    // in use, it plays through the mixer instead (see the mixer block below).
    void play(const godot::String& action, int track = 0, double mix = -1.0);
    // Stops playing and rewinds to the start of the action.
    void stop();
    bool is_playing() const;

    // Bounds of the drawn quads of the current pose. GAME-052: in `space` (node space by
    // default, which is character space unless the node is flipped).
    godot::Rect2 get_pose_bounds(int space = SPACE_NODE);
    // World transform of a character node (bone, group, …) in the current pose, in
    // character (local) space; identity when there is no such node.
    godot::Transform2D get_character_node_transform(const godot::String& node_name);
    // GAME-012 (vecto_character_order.cpp): the index buffer the slot's mesh item draws with
    // now, read back from the RenderingServer; empty without a mesh item. For checks and
    // debugging: it changes when a keyed In Front re-stacks a Live Mesh attachment.
    godot::PackedInt32Array get_mesh_draw_indices(const godot::String& slot_name);
    // GAME-035 (vecto_character_order.cpp): the slot names back to front as the canvas items
    // draw them now, after Draw Order (runtime/spec/format.md section 24).
    godot::PackedStringArray get_slot_draw_order();

    // GAME-020: targets game code sets for the character's constraints
    // (vecto_character_targets.cpp). A node, for example an IK target or an external target,
    // takes a position in character (local) space or a world rotation in degrees until it is
    // cleared; it survives character reloads. False and a warning for an unknown node.
    bool set_target(const godot::String& node_name, const godot::Vector2& position);
    bool set_target_rotation(const godot::String& node_name, double degrees);
    bool clear_target(const godot::String& node_name);
    void clear_targets();
    // Names of the nodes constraints follow: external targets and every constraint target.
    godot::PackedStringArray get_target_names();
    // --- GAME-021: secondary motion (vecto_character_secondary.cpp; runtime/spec/format.md
    // section 14.6) -----------------------------------------------------------------
    // Spring, Delay and Spring Chain constraints step with the game's frame time and the
    // node's global transform, so moving the node swings hair and tails, also while no
    // action plays. advance() and advance_secondary_motion() step them by the given time.
    // reset_secondary_motion() starts them at rest (after the pre-roll), for example
    // after moving the character by a jump; a move longer than teleport_distance in one
    // frame does that by itself (0, the default, never). secondary_preroll: seconds a
    // Spring Chain hangs still on a reset or spawn (-1: each chain's own Pre-roll).
    // world_gravity: gravity points down in the game world instead of turning with the node.
    void reset_secondary_motion();
    bool has_secondary_motion() const;
    void advance_secondary_motion(double seconds);
    void set_secondary_preroll(double seconds);
    double get_secondary_preroll() const;
    void set_world_gravity(bool enabled);
    bool get_world_gravity() const;
    void set_teleport_distance(double distance);
    double get_teleport_distance() const;
    // GAME-022: controls game code sets (vecto_character_controls.cpp), for example a blink
    // slider: set_control("blink", 1.0). The value replaces the action's, clamped to the
    // control's range, until it is cleared; it survives character reloads. A 2D region control
    // takes set_control_vector. False and a warning for an unknown control.
    bool set_control(const godot::String& control_name, double value);
    bool set_control_vector(const godot::String& control_name, const godot::Vector2& value);
    double get_control(const godot::String& control_name);
    godot::Vector2 get_control_vector(const godot::String& control_name);
    bool clear_control(const godot::String& control_name);
    void clear_controls();
    godot::PackedStringArray get_control_names();
    // "kind" ("slider" or "region"), "min" and "max" (Vector2), "neutral" (Vector2) and "step".
    godot::Dictionary get_control_range(const godot::String& control_name);
    // --- GAME-030: the mixer (vecto_character_mixer.cpp; runtime/spec/format.md
    // section 12) ---------------------------------------------------------------------
    // Tracks are layers numbered from 0 to 63; each higher track blends over the ones
    // below it by its weight. play(action, track, mix) starts an action on a track,
    // crossfading from what the track showed over `mix` seconds; a mix of -1 takes the
    // time set with set_mix_time for that pair, otherwise the default mix time. The
    // first mixer call carries the action and time already showing into track 0, so
    //   play("walk"); ...; play("run", 0, 0.2); queue("idle")
    // fades from walk to run and plays idle when run ends. An additive track adds its
    // actions' movement (offset from their first key; scale and stretch as ratios) to the
    // tracks below. While the mixer is in use, `action` and `time` report track 0;
    // setting either, or stop(), returns to the single-action playback above, which
    // continues from track 0's action and time. The mixer belongs to the loaded
    // character: assigning or reimporting the character resets it.

    // Queues `action` on a track: it starts when the current action ends (a looping
    // action at the end of its cycle), at once on an empty track. False if unknown.
    bool queue(const godot::String& action, int track = 0, double mix = -1.0);
    // Empties a track's queue and fades the track out over `mix` seconds (0: at once).
    void clear_track(int track, double mix = 0.0);
    // How much of the track shows over the tracks below it, 0 to 1 (default 1).
    void set_track_weight(int track, double weight);
    double get_track_weight(int track) const;
    // Playback rate of the track, on top of `speed` (default 1).
    void set_track_time_scale(int track, double scale);
    double get_track_time_scale(int track) const;
    // An additive track adds to the tracks below instead of replacing them.
    void set_track_additive(int track, bool additive);
    bool is_track_additive(int track) const;
    // Loop of the track's current action (each action starts with its own Loop).
    void set_track_loop(int track, bool loop);
    // Current action of a track ("" when empty) and its time in seconds.
    godot::String get_track_action(int track) const;
    double get_track_time(int track) const;
    // Crossfade time from one action to another ("" is the empty track); a negative time
    // removes the pair. The default applies to every other pair (initially 0).
    void set_mix_time(const godot::String& from, const godot::String& to, double seconds);
    void set_default_mix_time(double seconds);
    double get_default_mix_time() const;
    // Moves playback forward by `seconds` (not scaled by `speed`), as a process step
    // would, also while stopped.
    void advance(double seconds);

    // --- GAME-031: events (vecto_character_events.cpp; runtime/spec/format.md section 13)
    // The signal event(name, integer, number, text) fires when playback passes an event
    // key of the playing action, once per pass: in single-action playback, on every mixer
    // track, across loops and during crossfades. Setting `time` or `action` (a seek) fires
    // nothing. An action on the mixer fires while its weight (track weight times its share
    // of a crossfade) is at least the event threshold, 0 to 1, default 0.5: the side that
    // shows at least half fires. 0 fires both sides of a crossfade.
    void set_event_threshold(double threshold);
    double get_event_threshold() const;

    // --- GAME-051: AnimationPlayer and AnimationTree (vecto_character_driven.cpp;
    // driven_layers.hpp, animation_library.hpp) ---------------------------------------
    // Every Action has the properties actions/<key>/time and actions/<key>/weight, which
    // the Animations of character.get_animation_library() key. Writing either (as an
    // AnimationPlayer or AnimationTree does each frame) hands the pose to them: the node
    // stops its own playback and the mixer, and poses the Actions with time / weight as
    // play time and weight as share, through the core's driven mode. Setting `action` or
    // `time`, play(), or a mixer call takes the pose back. The values are not saved.
    // The generated method tracks call _animation_event, which emits `event` when the
    // Action's share is at least the event threshold.
    void _animation_event(const godot::String& action, const godot::String& name, int64_t integer, double number,
                          const godot::String& text);

    // --- GAME-013: corrections (vecto_character_deformation.cpp; runtime/spec/format.md,
    // "Pose-driven corrections"). For a character exported with Deformation Both, which data
    // set moves its Mesh-bound parts: 0 Automatic (Live Mesh), 1 Live Mesh, 2 Corrections. A
    // character with one data set uses it. Kept across character reloads. The full
    // per-instance API and level of detail are GAME-052.
    void set_deformation(int mode);
    int get_deformation() const;

    // --- GAME-052: code API and level of detail (vecto_character_queries.cpp,
    // vecto_character_bones.cpp, vecto_character_lod.cpp; runtime/spec/format.md section 19).
    //
    // Spaces (the Space constants; every query takes one, default SPACE_NODE):
    //   SPACE_CHARACTER  where the runtime core poses the character (X right, Y down, units).
    //   SPACE_NODE       this node's local space: character space mirrored by flip_h / flip_v
    //                    about the node's origin (equal to character space without a flip).
    //   SPACE_GLOBAL     the canvas (global) space: get_global_transform() * node space.
    //   SPACE_LOCAL      a node's transform relative to the frame its parent gives it (Bone
    //                    under Bone: the parent's joint frame; otherwise its carried frame).
    //                    Only get_bone_transform and get_bone_tip take it; elsewhere it means
    //                    SPACE_NODE.
    // A node argument is a name (String) or an index (int, node order). Queries read the last
    // pose: without a level of detail they pose first when something changed; while an update
    // rate holds the drawing or the node is paused off screen they read the drawn pose.
    enum Space { SPACE_LOCAL = 0, SPACE_CHARACTER = 1, SPACE_NODE = 2, SPACE_GLOBAL = 3 };
    enum DeformationMode {
        DEFORMATION_AUTOMATIC = 0,
        DEFORMATION_LIVE_MESH = 1,
        DEFORMATION_CORRECTIONS = 2,
        DEFORMATION_SKINNING = 3,
    };

    // Nodes and Bones.
    int get_character_node_count();
    godot::PackedStringArray get_character_node_names();
    godot::PackedStringArray get_bone_names();
    int get_character_node_index(const godot::String& node_name);
    int get_character_node_parent(const godot::Variant& node);
    bool is_bone(const godot::Variant& node);
    double get_bone_length(const godot::Variant& node);
    // The node's joint frame (for a Bone: origin at its joint, X along it) in `space`.
    godot::Transform2D get_bone_transform(const godot::Variant& node, int space = SPACE_NODE);
    // A Bone's tip: its joint plus its length times its stretch along its X axis.
    godot::Vector2 get_bone_tip(const godot::Variant& node, int space = SPACE_NODE);
    // Conversions between character space and node space (the flip).
    godot::Vector2 character_to_node(const godot::Vector2& point) const;
    godot::Vector2 node_to_character(const godot::Vector2& point) const;
    godot::Transform2D get_character_to_node_transform() const;
    // Bounds: the current pose (get_pose_bounds above, now with a space), the authored rest
    // bounds of the file, and the culling rectangle the drawing uses.
    godot::Rect2 get_rest_bounds(int space = SPACE_NODE);
    godot::Rect2 get_culling_rect(int space = SPACE_NODE);
    // Hit tests against the drawn quads and mesh triangles of the current pose (texture
    // alpha is not read; a triangle whose three vertices are fully transparent does not
    // hit). hit_test returns the topmost hit as {slot, slot_index, attachment,
    // attachment_index, kind}, kind "drawn"; an empty Dictionary when nothing is hit.
    // hit_test_all returns every slot hit, topmost first. Bounds attachments (GAME-034) will
    // add hits of kind "bounds".
    godot::Dictionary hit_test(const godot::Vector2& point, int space = SPACE_NODE);
    godot::Array hit_test_all(const godot::Vector2& point, int space = SPACE_NODE);

    // --- GAME-034: bounds, clips and attach points (spec section 23) ----------------------
    // A drawn hit on a clipped slot counts only inside its clip. hit_test_all appends, after
    // the drawn hits, one entry {bounds, bounds_index, kind "bounds"} per bounds shape that
    // contains the point, in file order.
    godot::PackedStringArray get_bounds_names();
    godot::PackedStringArray get_clip_names();
    godot::PackedStringArray get_attach_point_names();
    // Whether the point is inside the named bounds shape in the drawn pose.
    bool is_point_in_bounds(const godot::String& bounds, const godot::Vector2& point, int space = SPACE_NODE);
    // The first bounds shape, in file order, that contains the point; "" when none does.
    godot::String hit_test_bounds(const godot::Vector2& point, int space = SPACE_NODE);
    // An attach point's frame in the drawn pose (its node's joint frame), in `space`
    // (SPACE_LOCAL is the frame its parent node gives, as get_bone_transform).
    godot::Transform2D get_attach_point_transform(const godot::String& point, int space = SPACE_NODE);

    // set_bone: game code overrides a node's local position, rotation (degrees) and scale,
    // blended into the sampled pose by `weight` (0 to 1) after the Actions and the mixer and
    // before the constraints; it stays until clear_bone or clear_bones and survives reloads.
    // False and a warning for an unknown node, an external target or a value that is not finite.
    bool set_bone(const godot::Variant& node, const godot::Vector2& position, double degrees,
                  const godot::Vector2& scale, double weight = 1.0);
    bool set_bone_position(const godot::Variant& node, const godot::Vector2& position, double weight = 1.0);
    bool set_bone_rotation(const godot::Variant& node, double degrees, double weight = 1.0);
    bool set_bone_scale(const godot::Variant& node, const godot::Vector2& scale, double weight = 1.0);
    bool clear_bone(const godot::Variant& node);
    void clear_bones();
    bool is_bone_overridden(const godot::Variant& node);

    // Flip: mirrors the whole character about the node's origin (drawing, bounds, hit tests;
    // targets are given in node space; secondary motion restarts at rest).
    void set_flip_h(bool flip);
    bool get_flip_h() const;
    void set_flip_v(bool flip);
    bool get_flip_v() const;
    // Level of detail. update_interval: pose every N-th process frame (1: every frame).
    // update_rate: poses per second (0: off; above 0 it replaces update_interval). Time,
    // the mixer and events advance every frame; secondary motion collects the time between
    // poses and steps it at its fixed rate in the next pose. pause_when_off_screen: no poses
    // while the culling rectangle is outside the viewport; on becoming visible the node poses
    // at once and secondary motion restarts at rest.
    void set_update_interval(int frames);
    int get_update_interval() const;
    void set_update_rate(double poses_per_second);
    double get_update_rate() const;
    void set_pause_when_off_screen(bool pause);
    bool get_pause_when_off_screen() const;
    bool is_on_screen() const;
    // The data set the meshes use under `deformation` (DEFORMATION_* constant; 0: the
    // character has no Mesh-bound parts).
    int get_deformation_in_effect();
    // For checks: how many poses the runtime core computed for this node.
    int64_t get_debug_pose_count() const;
    // GAME-061: the runtime's work counters and this node's buffer uploads (poses, outputs,
    // mesh_solves, meshes, uploads).
    godot::Dictionary get_debug_work() const;

protected:
    // GAME-051: the driven properties.
    bool _set(const godot::StringName& p_name, const godot::Variant& p_value);
    bool _get(const godot::StringName& p_name, godot::Variant& r_ret) const;
    void _get_property_list(godot::List<godot::PropertyInfo>* p_list) const;
    static void bind_driven_methods();
    static void bind_order_methods();  // GAME-012
    static void _bind_methods();
    // GAME-030: binds the mixer methods above.
    static void bind_mixer_methods();
    // GAME-031: binds the event signal and methods above.
    static void bind_event_methods();
    // GAME-021: binds the secondary-motion methods and properties above.
    static void bind_secondary_methods();
    void _notification(int p_what);
    void _validate_property(godot::PropertyInfo& p_property) const;

private:
    struct RunRender {
        godot::RID item;
        godot::RID mesh;
        godot::RID material;
        godot::PackedByteArray vertex_bytes;
        godot::PackedByteArray attribute_bytes;
        std::uint32_t vertex_stride = 0;
        std::uint32_t position_offset = 0;
        std::uint32_t attribute_stride = 0;
        std::uint32_t uv_offset = 0;
        std::uint32_t color_offset = 0;
    };

    void on_character_changed();
    bool ensure_instance();
    void apply_action();
    bool evaluate();
    void build_render();
    void free_render();
    void upload();
    void update_processing();
    // GAME-030: mixer mode.
    bool mixer_active() const;
    bool enter_mixer();
    void leave_mixer();
    void play_mixed(const godot::String& action, int track, double mix);

    // GAME-020: targets game code set (vecto_character_targets.cpp).
    struct TargetEntry {
        std::string name;
        bool position = false;
        bool rotation = false;
        double x = 0.0;
        double y = 0.0;
        double degrees = 0.0;
    };
    static void bind_target_methods();
    TargetEntry* target_entry(const godot::String& node_name, bool create);
    void give_targets();
    void apply_targets();
    void widen_reach_for_targets();
    std::vector<TargetEntry> targets_;
    // GAME-021: secondary motion (vecto_character_secondary.cpp).
    bool step_secondary_motion(double seconds);
    void give_secondary_settings();
    void start_secondary_motion();
    void place_secondary_motion();
    double secondary_preroll_ = -1.0;
    bool world_gravity_ = false;
    double teleport_distance_ = 0.0;
    // GAME-022: controls game code set (vecto_character_controls.cpp).
    struct ControlEntry {
        std::string name;
        double x = 0.0;
        double y = 0.0;
        bool vector = false;
    };
    static void bind_control_methods();
    void give_controls();
    void apply_controls();
    std::vector<ControlEntry> controls_;

    godot::Ref<VectoCharacterData> character_;
    std::uint64_t revision_ = 0;
    std::unique_ptr<vecto_runtime::Instance> instance_;
    vecto_runtime::Pose pose_;
    bool pose_current_ = false;
    std::uint64_t uploaded_output_ = 0;  // GAME-061: Pose::output_stamp() of the last upload
    int64_t upload_count_ = 0;           // GAME-061: uploads of new output
    bool bone_changed_ = false;          // GAME-061: the last override_bone calls changed a value

    MeshLayout layout_;
    Bounds reach_;
    std::vector<vecto_runtime::Vertex> quad_vertices_;
    std::vector<RunRender> runs_;
    std::array<godot::RID, 4> shaders_{};
    MeshAttachmentRender meshes_;  // GAME-010: mesh attachments
    // --- GAME-034 (vecto_character_points.cpp) ---------------------------------------------
    ClipRender clips_;  // clipped runs and meshes
    static void bind_point_methods();
    // A drawn hit on a clipped slot counts only inside its clip; bounds hits follow drawn hits.
    bool inside_clip(std::uint32_t slot, const godot::Vector2& at) const;
    void append_bounds_hits(godot::Array& hits, const godot::Vector2& at) const;

    DrawOrderRender draw_order_render_;  // GAME-035: draw indices by Draw Order
    // The render resources match the instance of this revision.
    bool render_built_ = false;
    std::uint64_t render_revision_ = 0;

    godot::String action_;
    double time_ = 0.0;
    double speed_ = 1.0;
    bool playing_ = false;
    // GAME-030: the mixer drives the pose (mixer mode).
    bool mixing_ = false;
    // GAME-031: events. fire_single_events fires the single action's keys between two play
    // times (seconds); emit_events emits and drains what fired.
    void fire_single_events(double from_seconds, double to_seconds);
    void emit_events();
    double event_threshold_ = 0.5;
    // GAME-051: driven by an AnimationPlayer or AnimationTree.
    DrivenState driven_;
    bool prepare_driven();
    void apply_driven();
    void leave_driven();
    void flush_driven();
    // GAME-013.
    static void bind_deformation_methods();
    int deformation_ = 0;

    // --- GAME-052 ------------------------------------------------------------------
    static void bind_query_methods();
    static void bind_bone_methods();
    static void bind_lod_methods();
    std::uint32_t node_from(const godot::Variant& node);
    godot::Transform2D character_to_space(int space) const;
    // Bone overrides game code set, by node name, given to each new instance.
    struct BoneEntry {
        std::string name;
        std::uint32_t channels = 0;
        double value[3][2] = {};
        double weight[3] = {};
    };
    bool override_bone(const godot::Variant& node, std::uint32_t channel, double x, double y, double weight);
    void give_bones();
    std::vector<BoneEntry> bones_;
    // Flip and level of detail.
    // Scope of one process frame: decides whether the frame poses, and draws what it deferred.
    class LodFrame {
    public:
        LodFrame(VectoCharacter& node, double seconds) : node_(node) {
            node_.lod_begin_frame(seconds);
        }
        ~LodFrame() {
            node_.lod_end_frame();
        }
        LodFrame(const LodFrame&) = delete;
        LodFrame& operator=(const LodFrame&) = delete;

    private:
        VectoCharacter& node_;
    };
    bool lod_active() const;
    bool lod_holds_pose() const;
    bool lod_defers_upload();
    void lod_begin_frame(double seconds);
    void lod_end_frame();
    void lod_counted_pose();
    void lod_new_instance();
    void lod_apply_render();
    void lod_grow_culling();
    void lod_screen_entered();
    void lod_screen_exited();
    bool lod_rect_on_screen() const;
    double flip_x() const {
        return flip_h_ ? -1.0 : 1.0;
    }
    double flip_y() const {
        return flip_v_ ? -1.0 : 1.0;
    }
    double flip_degrees(double degrees) const;
    bool flip_h_ = false;
    bool flip_v_ = false;
    int update_interval_ = 1;
    double update_rate_ = 0.0;
    bool pause_off_screen_ = false;
    bool on_screen_ = true;
    bool notifier_on_screen_ = false;
    bool lod_update_now_ = false;
    bool lod_dirty_ = false;
    bool lod_has_pose_ = false;
    int64_t lod_frame_ = 0;
    double lod_clock_ = 0.0;
    int64_t pose_count_ = 0;

    // --- GAME-044: atlas Sizes (vecto_character_atlas.cpp; runtime/spec/format.md section 21).
    // `atlas_size` is the wanted texels per texel of the file's main pages (1: the main Size,
    // which is 1x when written); the node draws the nearest Size whose textures all loaded.
public:
    void set_atlas_size(double ratio);
    double get_atlas_size() const;
    // The Size drawn now (0: the main Size) and each Size's ratio, main first.
    int get_drawn_atlas_size() const;
    godot::PackedFloat64Array get_atlas_sizes() const;

private:
    static void bind_atlas_methods();
    // The drawn Size's textures, one per page of a Size, taken from all imported pages.
    godot::TypedArray<godot::Texture2D> atlas_pages(const godot::TypedArray<godot::Texture2D>& all);
    double atlas_size_ = 1.0;
    int drawn_atlas_size_ = 0;

public:
    // GAME-032 (vecto_character_skins.cpp; runtime/spec/format.md section 22): skins game code
    // shows, drawings it puts in a slot and slot tints. The node keeps them across reloads.
    bool set_skin(const godot::String& skin_name);
    bool add_skin(const godot::String& skin_name);
    void clear_skins();
    void reset_skins();
    godot::PackedStringArray get_skins();
    godot::PackedStringArray get_skin_names();
    bool set_attachment(const godot::String& slot_name, const godot::String& drawing_name);
    bool clear_attachment(const godot::String& slot_name);
    bool set_slot_color(const godot::String& slot_name, const godot::Color& color);
    bool clear_slot_color(const godot::String& slot_name);

private:
    static void bind_skin_methods();
    void give_skins();
    void apply_skins();
    bool skins_chosen_ = false;  // false: the setup skin
    std::vector<std::string> skins_;
    std::vector<std::pair<std::string, std::string>> attachments_;  // slot, drawing
    std::vector<std::pair<std::string, godot::Color>> slot_colors_;

    // --- GAME-050: the Godot editor experience ---------------------------------------
    // The starting state the scene saves (action, skin, playing, time), the Mixing group
    // (default_mix_time, Mix Times rows given to the mixer after every load), the Animation
    // Player attachment, the Debug drawings and, in the editor only, the Preview group.
    // Editor-only code (Preview, debug drawing, configuration warnings) is compiled into debug
    // libraries only (DEBUG_ENABLED); release libraries keep the Debug properties inert.
public:
    // `playing`: on plays from `time` when the game starts (play()); off pauses there. In the
    // editor it does not animate the node; the Preview group does.
    void set_playing(bool playing);
    // The `skin` property: one Skin (set_skin), or empty for the setup skins (reset_skins).
    void _set_skin_property(const godot::String& skin_name);
    godot::String _get_skin_property() const;
    // Mix Times (vecto_character_mix_table.cpp): rows mix_<i>/from, /to, /time.
    void set_mix_count(int count);
    int get_mix_count() const;
    // Animation Player (vecto_character_player.cpp): an AnimationMixer that gets this
    // character's Actions as its global ("") animation library while both are in the tree.
    void set_animation_player(const godot::NodePath& path);
    godot::NodePath get_animation_player() const;
    // Debug drawings (vecto_character_debug_draw.cpp); drawn in debug libraries only.
    void set_debug_bones(bool enabled);
    bool get_debug_bones() const;
    void set_debug_bounds(bool enabled);
    bool get_debug_bounds() const;
    void set_debug_meshes(bool enabled);
    bool get_debug_meshes() const;
    void set_debug_clips(bool enabled);
    bool get_debug_clips() const;
    void set_debug_points(bool enabled);
    bool get_debug_points() const;
#ifdef DEBUG_ENABLED
    // Preview (vecto_character_preview.cpp): editor only, never saved, no-ops in a game.
    void set_preview_action(const godot::String& action);
    godot::String get_preview_action() const;
    void set_preview_skin(const godot::String& skin_name);
    godot::String get_preview_skin() const;
    void set_preview_time(double seconds);
    double get_preview_time() const;
    void set_preview_playing(bool playing);
    bool get_preview_playing() const;
    // For checks: the primitives the last debug drawing added, per drawing.
    godot::Dictionary _get_debug_draw_counts() const;
    godot::PackedStringArray _get_configuration_warnings() const override;

protected:
    bool _property_can_revert(const godot::StringName& p_name) const;
    bool _property_get_revert(const godot::StringName& p_name, godot::Variant& r_property) const;
#endif

private:
    enum DebugDraw : std::uint32_t {
        DEBUG_DRAW_BONES = 1u << 0,
        DEBUG_DRAW_BOUNDS = 1u << 1,
        DEBUG_DRAW_MESHES = 1u << 2,
        DEBUG_DRAW_CLIPS = 1u << 3,
        DEBUG_DRAW_POINTS = 1u << 4,
    };
    struct MixRow {
        godot::String from;
        godot::String to;
        double seconds = 0.0;
    };
    static void bind_editor_properties();
    // A drop-down hint: a blank entry, `names`, and `kept` when the file no longer has it.
    static godot::String choice_hint(const godot::PackedStringArray& names, const godot::String& kept);
    godot::PackedStringArray skin_set_names() const;
    double action_length(const godot::String& action) const;  // -1 without such an Action
    bool mix_table_in_use() const;
    void apply_mix_table();
    bool set_mix_row(const godot::StringName& name, const godot::Variant& value);
    bool get_mix_row(const godot::StringName& name, godot::Variant& value) const;
    void append_mix_rows(godot::List<godot::PropertyInfo>* list) const;
    void attach_player();
    void detach_player();
    void refill_player_library();
    void set_debug_flag(std::uint32_t flag, bool enabled);
    void refresh_debug_draw();
    void free_debug_draw();
    double shown_time() const {
#ifdef DEBUG_ENABLED
        return preview_active_ ? preview_time_ : time_;
#else
        return time_;
#endif
    }
    std::vector<MixRow> mixes_;
    double default_mix_time_ = 0.0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> applied_mixes_;  // pairs given to the mixer
    godot::NodePath animation_player_;
    godot::Ref<godot::AnimationLibrary> player_library_;
    std::uint64_t player_mixer_ = 0;  // instance id of the mixer holding player_library_
    std::uint32_t debug_flags_ = 0;
#ifdef DEBUG_ENABLED
    void validate_editor_property(godot::PropertyInfo& property) const;
    void append_configuration_warnings(godot::PackedStringArray& warnings) const;
    bool editor_process(double seconds, bool secondary);
    bool editor_wants_process() const;
    void apply_preview_action();
    void give_preview_skin();
    void end_preview();
    void start_preview();
    bool preview_active_ = false;
    godot::String preview_action_;
    godot::String preview_skin_;
    double preview_time_ = 0.0;
    bool preview_playing_ = false;
    godot::RID debug_item_;
    std::array<std::int64_t, 5> debug_counts_{};
#endif
};

}  // namespace vecto_godot

VARIANT_ENUM_CAST(vecto_godot::VectoCharacter::Space);  // GAME-052
VARIANT_ENUM_CAST(vecto_godot::VectoCharacter::DeformationMode);  // GAME-052
