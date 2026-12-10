// GAME-052: flip and level of detail of a VectoCharacter (runtime/spec/format.md section 19).
//
// * Flip mirrors the drawing through the child canvas items' transform; the runtime core
//   still poses in character space, and every query converts (vecto_character_queries.cpp).
// * An update interval or rate poses only on some process frames: the frame's time, mixer and
//   events still advance every frame, upload() is deferred until the next update frame, and
//   queries read the drawn pose. Secondary motion collects the time between poses.
// * Pause when off screen: no update frames while the culling rectangle is outside the
//   viewport (the node's own test against its viewport, or the RenderingServer's visibility
//   notifier for any viewport). The first visible frame poses at once and restarts secondary
//   motion at rest, as after a teleport.
// * Culling: the bounds every authored pose reaches, grown by every target the game set and
//   by every pose the node draws, plus a margin; bounded, and never smaller than a drawn pose.

#include "vecto_character.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <algorithm>
#include <cmath>

namespace vecto_godot {

namespace {

// The culling rectangle around `reach`, with the margin for motion between frames.
godot::Rect2 culling_area(const Bounds& reach) {
    if (reach.empty) {
        return godot::Rect2();
    }
    const float width = reach.max_x - reach.min_x;
    const float height = reach.max_y - reach.min_y;
    const float margin = 0.1f * std::max(width, height) + 1.0f;
    return godot::Rect2(reach.min_x - margin, reach.min_y - margin, width + 2.0f * margin, height + 2.0f * margin);
}

godot::Rect2 mapped(const godot::Transform2D& transform, const godot::Rect2& rect) {
    const godot::Vector2 corners[4] = {rect.position, rect.position + godot::Vector2(rect.size.x, 0.0f),
                                       rect.position + rect.size, rect.position + godot::Vector2(0.0f, rect.size.y)};
    godot::Rect2 result(transform.xform(corners[0]), godot::Vector2());
    for (const godot::Vector2& corner : corners) {
        result = result.expand(transform.xform(corner));
    }
    return result;
}

bool contains(const Bounds& outer, const Bounds& inner) {
    return inner.empty || (!outer.empty && inner.min_x >= outer.min_x && inner.min_y >= outer.min_y &&
                           inner.max_x <= outer.max_x && inner.max_y <= outer.max_y);
}

}  // namespace

void VectoCharacter::bind_lod_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;
    ClassDB::bind_method(D_METHOD("set_flip_h", "flip"), &VectoCharacter::set_flip_h);
    ClassDB::bind_method(D_METHOD("get_flip_h"), &VectoCharacter::get_flip_h);
    ClassDB::bind_method(D_METHOD("set_flip_v", "flip"), &VectoCharacter::set_flip_v);
    ClassDB::bind_method(D_METHOD("get_flip_v"), &VectoCharacter::get_flip_v);
    ClassDB::bind_method(D_METHOD("set_update_interval", "frames"), &VectoCharacter::set_update_interval);
    ClassDB::bind_method(D_METHOD("get_update_interval"), &VectoCharacter::get_update_interval);
    ClassDB::bind_method(D_METHOD("set_update_rate", "poses_per_second"), &VectoCharacter::set_update_rate);
    ClassDB::bind_method(D_METHOD("get_update_rate"), &VectoCharacter::get_update_rate);
    ClassDB::bind_method(D_METHOD("set_pause_when_off_screen", "pause"), &VectoCharacter::set_pause_when_off_screen);
    ClassDB::bind_method(D_METHOD("get_pause_when_off_screen"), &VectoCharacter::get_pause_when_off_screen);
    ClassDB::bind_method(D_METHOD("is_on_screen"), &VectoCharacter::is_on_screen);
    ClassDB::bind_method(D_METHOD("get_debug_pose_count"), &VectoCharacter::get_debug_pose_count);
    ClassDB::bind_method(D_METHOD("get_debug_work"), &VectoCharacter::get_debug_work);  // GAME-061
    ADD_GROUP("Flip", "flip_");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "flip_h"), "set_flip_h", "get_flip_h");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "flip_v"), "set_flip_v", "get_flip_v");
    ADD_GROUP("Level of Detail", "");
    ADD_PROPERTY(PropertyInfo(godot::Variant::INT, "update_interval", godot::PROPERTY_HINT_RANGE,
                              "1,60,1,or_greater,suffix:frames"),
                 "set_update_interval", "get_update_interval");
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "update_rate", godot::PROPERTY_HINT_RANGE,
                              "0,120,0.1,or_greater,suffix:/s"),
                 "set_update_rate", "get_update_rate");
    ADD_PROPERTY(PropertyInfo(godot::Variant::BOOL, "pause_when_off_screen"), "set_pause_when_off_screen",
                 "get_pause_when_off_screen");
    ADD_GROUP("", "");  // the properties registered after these stay outside the group
}

// --- flip --------------------------------------------------------------------------

void VectoCharacter::set_flip_h(bool flip) {
    if (flip == flip_h_) {
        return;
    }
    flip_h_ = flip;
    uploaded_output_ = 0;  // GAME-061: draw again, even if the pose is the same
    lod_apply_render();
    give_targets();  // targets are given in node space
    if (instance_) {
        // A mirrored placement is a jump for world-space secondary motion: restart it at rest.
        place_secondary_motion();
        instance_->secondary_motion().reset();
    }
    pose_current_ = false;
    upload();
}

bool VectoCharacter::get_flip_h() const {
    return flip_h_;
}

void VectoCharacter::set_flip_v(bool flip) {
    if (flip == flip_v_) {
        return;
    }
    flip_v_ = flip;
    uploaded_output_ = 0;  // GAME-061: draw again, even if the pose is the same
    lod_apply_render();
    give_targets();
    if (instance_) {
        place_secondary_motion();
        instance_->secondary_motion().reset();
    }
    pose_current_ = false;
    upload();
}

bool VectoCharacter::get_flip_v() const {
    return flip_v_;
}

// A world rotation in node space to character space: a mirror turns an angle around.
double VectoCharacter::flip_degrees(double degrees) const {
    if (flip_h_ && flip_v_) {
        return degrees + 180.0;
    }
    if (flip_h_) {
        return 180.0 - degrees;
    }
    if (flip_v_) {
        return -degrees;
    }
    return degrees;
}

// --- update rate and off-screen pause -------------------------------------------------

void VectoCharacter::set_update_interval(int frames) {
    if (std::max(1, frames) == update_interval_) {
        return;  // GAME-061: the interval it already has keeps its frame count
    }
    update_interval_ = std::max(1, frames);
    lod_frame_ = 0;
}

int VectoCharacter::get_update_interval() const {
    return update_interval_;
}

void VectoCharacter::set_update_rate(double poses_per_second) {
    const double rate = std::isfinite(poses_per_second) && poses_per_second > 0.0 ? poses_per_second : 0.0;
    if (rate == update_rate_) {
        return;  // GAME-061: the rate it already has keeps its clock
    }
    update_rate_ = rate;
    lod_clock_ = 0.0;
}

double VectoCharacter::get_update_rate() const {
    return update_rate_;
}

void VectoCharacter::set_pause_when_off_screen(bool pause) {
    if (pause == pause_off_screen_) {
        return;  // GAME-061: no change, no render update
    }
    pause_off_screen_ = pause;
    if (!pause) {
        on_screen_ = true;
    }
    lod_apply_render();
}

bool VectoCharacter::get_pause_when_off_screen() const {
    return pause_off_screen_;
}

bool VectoCharacter::is_on_screen() const {
    return notifier_on_screen_ || lod_rect_on_screen();
}

int64_t VectoCharacter::get_debug_pose_count() const {
    return pose_count_;
}

// GAME-061: the runtime's own work counters (vecto_runtime::Instance::work) and the buffer
// uploads of this node, for tests and profiling of the sleep check.
godot::Dictionary VectoCharacter::get_debug_work() const {
    godot::Dictionary work;
    const vecto_runtime::Instance::Work counted = instance_ ? instance_->work() : vecto_runtime::Instance::Work{};
    work["poses"] = static_cast<int64_t>(counted.poses);
    work["outputs"] = static_cast<int64_t>(counted.outputs);
    work["mesh_solves"] = static_cast<int64_t>(counted.mesh_solves);
    work["meshes"] = static_cast<int64_t>(counted.meshes);
    work["uploads"] = upload_count_;
    return work;
}

bool VectoCharacter::lod_active() const {
    return update_interval_ > 1 || update_rate_ > 0.0 || (pause_off_screen_ && !on_screen_);
}

bool VectoCharacter::lod_holds_pose() const {
    return lod_active() && !lod_update_now_ && lod_has_pose_;
}

// upload() outside an update frame: remembered, and drawn by the next update frame. The first
// pose of an instance (its spawn) is never deferred.
bool VectoCharacter::lod_defers_upload() {
    if (!lod_active() || lod_update_now_ || !lod_has_pose_) {
        lod_dirty_ = false;
        return false;
    }
    lod_dirty_ = true;
    if (is_inside_tree() && !is_processing_internal()) {
        set_process_internal(true);
    }
    return true;
}

void VectoCharacter::lod_begin_frame(double seconds) {
    lod_update_now_ = true;
    if (pause_off_screen_) {
        const bool was_on_screen = on_screen_;
        on_screen_ = is_on_screen();
        if (!on_screen_) {
            lod_update_now_ = false;
            return;
        }
        if (!was_on_screen) {
            // Catch-up: pose at once; secondary motion starts at rest, as after a teleport.
            lod_frame_ = 1;
            lod_clock_ = 0.0;
            if (instance_) {
                place_secondary_motion();
                instance_->secondary_motion().reset();
            }
            pose_current_ = false;
            lod_dirty_ = true;
            uploaded_output_ = 0;  // GAME-061: back on screen, upload even an unchanged pose
            return;
        }
    }
    if (update_rate_ > 0.0) {
        const double period = 1.0 / update_rate_;
        lod_clock_ += seconds;
        if (lod_clock_ + period * 1e-6 < period) {
            lod_update_now_ = false;
            return;
        }
        // One pose per frame at most; after a long frame the clock keeps only the remainder.
        lod_clock_ = std::max(0.0, std::fmod(lod_clock_ - period, period));
        return;
    }
    if (update_interval_ > 1) {
        lod_update_now_ = lod_frame_ % update_interval_ == 0;
        ++lod_frame_;
    }
}

void VectoCharacter::lod_end_frame() {
    if (lod_update_now_ && lod_dirty_) {
        upload();
    }
    lod_update_now_ = false;
    update_processing();
}

void VectoCharacter::lod_counted_pose() {
    ++pose_count_;
    lod_has_pose_ = true;
}

void VectoCharacter::lod_new_instance() {
    lod_has_pose_ = false;
    give_bones();
}

// --- drawing: flip transform, culling bounds, visibility notifier ----------------------------

void VectoCharacter::lod_apply_render() {
    godot::RenderingServer* server = godot::RenderingServer::get_singleton();
    if (server == nullptr || !render_built_) {
        return;
    }
    const godot::Transform2D flip = get_character_to_node_transform();
    for (const RunRender& run : runs_) {
        server->canvas_item_set_transform(run.item, flip);
    }
    meshes_.set_transform(flip);
    const godot::Rect2 area = culling_area(reach_);
    const godot::AABB aabb(godot::Vector3(area.position.x, area.position.y, 0.0f),
                           godot::Vector3(area.size.x, area.size.y, 0.0f));
    for (const RunRender& run : runs_) {
        server->mesh_set_custom_aabb(run.mesh, aabb);
    }
    meshes_.set_aabb(aabb);
    // The node's own canvas item draws nothing; it carries the notifier in node space.
    server->canvas_item_set_visibility_notifier(get_canvas_item(), pause_off_screen_, mapped(flip, area),
                                                callable_mp(this, &VectoCharacter::lod_screen_entered),
                                                callable_mp(this, &VectoCharacter::lod_screen_exited));
#ifdef DEBUG_ENABLED
    if (debug_item_.is_valid()) {
        server->canvas_item_set_transform(debug_item_, flip);  // GAME-050: the Debug drawings flip too
    }
#endif
}

// After each drawn pose: the culling bounds grow to hold it and every target the game set.
void VectoCharacter::lod_grow_culling() {
    Bounds grown = reach_;
    const Bounds drawn = pose_bounds(pose_);
    if (!drawn.empty) {
        grown.add(drawn.min_x, drawn.min_y);
        grown.add(drawn.max_x, drawn.max_y);
    }
    const Bounds before = reach_;
    reach_ = grown;
    widen_reach_for_targets();
    if (!contains(before, reach_)) {
        lod_apply_render();
    }
}

void VectoCharacter::lod_screen_entered() {
    notifier_on_screen_ = true;
}

void VectoCharacter::lod_screen_exited() {
    notifier_on_screen_ = false;
}

// The culling rectangle against this node's viewport.
bool VectoCharacter::lod_rect_on_screen() const {
    if (!is_inside_tree()) {
        return false;
    }
    godot::Viewport* viewport = get_viewport();
    if (viewport == nullptr) {
        return true;
    }
    const godot::Rect2 area = culling_area(reach_);
    if (area.size.x <= 0.0f && area.size.y <= 0.0f) {
        return false;
    }
    const godot::Transform2D to_screen = get_global_transform_with_canvas() * get_character_to_node_transform();
    const godot::Rect2 screen(godot::Vector2(), viewport->get_visible_rect().size);
    return mapped(to_screen, area).intersects(screen, true);
}

}  // namespace vecto_godot
