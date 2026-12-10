// GAME-050: the Debug drawings of VectoCharacter (vecto_character.hpp, the GAME-050 block).
//
// debug_bones, debug_bounds, debug_meshes, debug_clips and debug_points draw, on top of the
// art, the current pose's Bones (as Godot's editor draws Bone2D), Bounds shapes (the
// collision-shape debug colour), mesh triangle edges (the path debug colour), Clip shapes
// (dashed outline in the navigation edge colour) and attach points (Marker2D's cross). The
// colours come from Godot only: the project's debug shape settings and, in the editor, the
// editor's bone colours (their defaults in a running game). Lines are 1 px at any zoom.
//
// The properties exist in every library; the drawing is compiled into debug and editor
// libraries only (DEBUG_ENABLED), so it shows in the editor and in debug runs, never in a
// release export.
#include "vecto_character.hpp"

#ifdef DEBUG_ENABLED
#include "vecto_runtime/clip_bounds.hpp"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#endif

namespace vecto_godot {

void VectoCharacter::set_debug_bones(bool enabled) {
    set_debug_flag(DEBUG_DRAW_BONES, enabled);
}

bool VectoCharacter::get_debug_bones() const {
    return (debug_flags_ & DEBUG_DRAW_BONES) != 0;
}

void VectoCharacter::set_debug_bounds(bool enabled) {
    set_debug_flag(DEBUG_DRAW_BOUNDS, enabled);
}

bool VectoCharacter::get_debug_bounds() const {
    return (debug_flags_ & DEBUG_DRAW_BOUNDS) != 0;
}

void VectoCharacter::set_debug_meshes(bool enabled) {
    set_debug_flag(DEBUG_DRAW_MESHES, enabled);
}

bool VectoCharacter::get_debug_meshes() const {
    return (debug_flags_ & DEBUG_DRAW_MESHES) != 0;
}

void VectoCharacter::set_debug_clips(bool enabled) {
    set_debug_flag(DEBUG_DRAW_CLIPS, enabled);
}

bool VectoCharacter::get_debug_clips() const {
    return (debug_flags_ & DEBUG_DRAW_CLIPS) != 0;
}

void VectoCharacter::set_debug_points(bool enabled) {
    set_debug_flag(DEBUG_DRAW_POINTS, enabled);
}

bool VectoCharacter::get_debug_points() const {
    return (debug_flags_ & DEBUG_DRAW_POINTS) != 0;
}

void VectoCharacter::set_debug_flag(std::uint32_t flag, bool enabled) {
    const std::uint32_t flags = enabled ? (debug_flags_ | flag) : (debug_flags_ & ~flag);
    if (flags == debug_flags_) {
        return;
    }
    debug_flags_ = flags;
    refresh_debug_draw();
}

#ifndef DEBUG_ENABLED

void VectoCharacter::refresh_debug_draw() {}

void VectoCharacter::free_debug_draw() {}

#else

namespace {

using godot::Color;
using godot::PackedColorArray;
using godot::PackedVector2Array;
using godot::RenderingServer;
using godot::Vector2;

// Index of each drawing in debug_counts_ and _get_debug_draw_counts().
enum Count : std::size_t { kBones, kBounds, kMeshes, kClips, kPoints };

constexpr float kThinLine = -1.0f;      // RenderingServer: a 1 px line at any zoom
constexpr float kMarkerExtents = 10.0f;  // Marker2D's default gizmo extents
constexpr float kDash = 4.0f;
constexpr float kGap = 3.0f;
// Marker2D's axis colours (Godot's editor axis_x_color / axis_y_color).
const Color kAxisX(0.96f, 0.20f, 0.32f);
const Color kAxisY(0.53f, 0.84f, 0.01f);

bool in_editor() {
    return godot::Engine::get_singleton()->is_editor_hint();
}

// A project setting, or `fallback` when the project does not have it.
Color project_color(const char* name, const Color& fallback) {
    godot::ProjectSettings* settings = godot::ProjectSettings::get_singleton();
    if (settings == nullptr || !settings->has_setting(name)) {
        return fallback;
    }
    return settings->get_setting(name);
}

// The editor's 2D bone settings; their default values in a running game (Bone2D draws
// nothing there).
struct BoneStyle {
    Color color1 = Color(1.0f, 1.0f, 1.0f, 0.7f);
    Color color2 = Color(0.6f, 0.6f, 0.6f, 0.7f);
    Color outline = Color(0.35f, 0.35f, 0.35f, 0.5f);
    float width = 5.0f;
};

BoneStyle bone_style() {
    BoneStyle style;
    if (!in_editor()) {
        return style;
    }
    godot::EditorInterface* editor = godot::EditorInterface::get_singleton();
    const godot::Ref<godot::EditorSettings> settings = editor != nullptr ? editor->get_editor_settings()
                                                                          : godot::Ref<godot::EditorSettings>();
    if (settings.is_null()) {
        return style;
    }
    const auto read = [&](const char* name, const godot::Variant& fallback) {
        return settings->has_setting(name) ? settings->get_setting(name) : fallback;
    };
    style.color1 = read("editors/2d/bone_color1", style.color1);
    style.color2 = read("editors/2d/bone_color2", style.color2);
    style.outline = read("editors/2d/bone_outline_color", style.outline);
    style.width = static_cast<float>(static_cast<double>(read("editors/2d/bone_width", style.width)));
    return style;
}

Vector2 apply(const double frame[6], double x, double y) {
    return Vector2(static_cast<float>(frame[0] * x + frame[2] * y + frame[4]),
                   static_cast<float>(frame[1] * x + frame[3] * y + frame[5]));
}

// The inverse of a 2x3 affine frame; false when singular.
bool invert(const double frame[6], double out[6]) {
    const double det = frame[0] * frame[3] - frame[1] * frame[2];
    if (det == 0.0 || !std::isfinite(det)) {
        return false;
    }
    out[0] = frame[3] / det;
    out[1] = -frame[1] / det;
    out[2] = -frame[2] / det;
    out[3] = frame[0] / det;
    out[4] = -(out[0] * frame[4] + out[2] * frame[5]);
    out[5] = -(out[1] * frame[4] + out[3] * frame[5]);
    return true;
}

void add_closed_line(RenderingServer& server, const godot::RID& item, PackedVector2Array points, const Color& color) {
    if (points.size() < 2) {
        return;
    }
    points.push_back(points[0]);
    PackedColorArray colors;
    colors.push_back(color);
    server.canvas_item_add_polyline(item, points, colors, kThinLine);
}

void add_dashed_outline(RenderingServer& server, const godot::RID& item, const PackedVector2Array& points,
                        const Color& color) {
    PackedVector2Array dashes;
    const int64_t count = points.size();
    for (int64_t index = 0; index < count; ++index) {
        const Vector2 a = points[index];
        const Vector2 b = points[(index + 1) % count];
        const float length = a.distance_to(b);
        if (length <= 0.0f) {
            continue;
        }
        const Vector2 direction = (b - a) / length;
        for (float start = 0.0f; start < length; start += kDash + kGap) {
            dashes.push_back(a + direction * start);
            dashes.push_back(a + direction * std::min(start + kDash, length));
        }
    }
    if (dashes.size() >= 2) {
        PackedColorArray colors;
        colors.push_back(color);
        server.canvas_item_add_multiline(item, dashes, colors, kThinLine);
    }
}

}  // namespace

void VectoCharacter::free_debug_draw() {
    if (!debug_item_.is_valid()) {
        return;
    }
    if (RenderingServer* server = RenderingServer::get_singleton()) {
        server->free_rid(debug_item_);
    }
    debug_item_ = godot::RID();
}

godot::Dictionary VectoCharacter::_get_debug_draw_counts() const {
    godot::Dictionary counts;
    counts["bones"] = debug_counts_[kBones];
    counts["bounds"] = debug_counts_[kBounds];
    counts["meshes"] = debug_counts_[kMeshes];
    counts["clips"] = debug_counts_[kClips];
    counts["points"] = debug_counts_[kPoints];
    return counts;
}

void VectoCharacter::refresh_debug_draw() {
    debug_counts_ = {};
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return;
    }
    if (debug_flags_ == 0 || !is_inside_tree() || !evaluate()) {
        if (debug_item_.is_valid()) {
            server->canvas_item_clear(debug_item_);
        }
        return;
    }
    if (!debug_item_.is_valid()) {
        debug_item_ = server->canvas_item_create();
        server->canvas_item_set_parent(debug_item_, get_canvas_item());
        server->canvas_item_set_draw_index(debug_item_, 1 << 30);  // above every drawn part
    }
    server->canvas_item_clear(debug_item_);
    // Drawn in character space; the item carries the flip like the drawn parts.
    server->canvas_item_set_transform(debug_item_, get_character_to_node_transform());
    const vecto_runtime::Character& character = instance_->character();

    if ((debug_flags_ & DEBUG_DRAW_MESHES) != 0) {
        const Color color = project_color("debug/shapes/paths/geometry_color", Color(0.1f, 1.0f, 0.7f, 0.4f));
        const auto vertices = pose_.vertices();
        const auto indices = pose_.indices();
        PackedVector2Array lines;
        for (const vecto_runtime::DrawItem& draw : pose_.draws()) {
            if (character.attachment(draw.attachment).kind !=
                static_cast<std::uint32_t>(vecto_runtime::AttachmentKind::mesh)) {
                continue;
            }
            for (std::uint32_t corner = 0; corner + 2 < draw.index_count; corner += 3) {
                const std::uint32_t* triangle = &indices[draw.first_index + corner];
                for (int edge = 0; edge < 3; ++edge) {
                    const vecto_runtime::Vertex& a = vertices[triangle[edge]];
                    const vecto_runtime::Vertex& b = vertices[triangle[(edge + 1) % 3]];
                    lines.push_back(Vector2(a.x, a.y));
                    lines.push_back(Vector2(b.x, b.y));
                }
                ++debug_counts_[kMeshes];
            }
        }
        if (lines.size() >= 2) {
            PackedColorArray colors;
            colors.push_back(color);
            server->canvas_item_add_multiline(debug_item_, lines, colors, kThinLine);
        }
    }

    const std::uint32_t bounds_kind = static_cast<std::uint32_t>(vecto_runtime::ShapeKind::bounds);
    const std::uint32_t clip_kind = static_cast<std::uint32_t>(vecto_runtime::ShapeKind::clip);
    const bool bounds = (debug_flags_ & DEBUG_DRAW_BOUNDS) != 0;
    const bool clips = (debug_flags_ & DEBUG_DRAW_CLIPS) != 0;
    if (bounds || clips) {
        const Color shape_color = project_color("debug/shapes/collision/shape_color", Color(0.0f, 0.6f, 0.7f, 0.42f));
        godot::ProjectSettings* settings = godot::ProjectSettings::get_singleton();
        const bool outlines = settings == nullptr || !settings->has_setting("debug/shapes/collision/draw_2d_outlines") ||
                              static_cast<bool>(settings->get_setting("debug/shapes/collision/draw_2d_outlines"));
        // Godot 4.3 and later name it under navigation/2d; 4.2 had no 2d level.
        const Color clip_color =
            project_color("debug/shapes/navigation/2d/geometry_edge_color",
                          project_color("debug/shapes/navigation/geometry_edge_color", Color(0.5f, 1.0f, 1.0f, 1.0f)));
        for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
            const vecto_runtime::ShapeRecord shape = character.shape(index);
            const bool is_bounds = shape.kind == bounds_kind;
            if (!(is_bounds && bounds) && !(shape.kind == clip_kind && clips)) {
                continue;
            }
            double inverse[6];
            double frame[6];
            if (!vecto_runtime::shape_inverse_frame(*instance_, index, inverse) || !invert(inverse, frame)) {
                continue;
            }
            for (std::uint32_t contour_index = 0; contour_index < shape.contour_count; ++contour_index) {
                const vecto_runtime::ShapeContourRecord contour = character.shape_contour(shape.first_contour + contour_index);
                PackedVector2Array points;
                for (std::uint32_t point = 0; point < contour.point_count; ++point) {
                    const vecto_runtime::ShapePointRecord at = character.shape_point(contour.first_point + point);
                    points.push_back(apply(frame, at.x, at.y));
                }
                if (!is_bounds) {
                    add_dashed_outline(*server, debug_item_, points, clip_color);
                    continue;
                }
                // As CollisionPolygon2D: filled in the shape colour, outlined when the project asks.
                const godot::PackedInt32Array triangles = godot::Geometry2D::get_singleton()->triangulate_polygon(points);
                if (!triangles.is_empty()) {
                    PackedColorArray fill;
                    fill.push_back(shape_color);
                    server->canvas_item_add_triangle_array(debug_item_, triangles, points, fill);
                }
                if (outlines) {
                    add_closed_line(*server, debug_item_, points, Color(shape_color, 1.0f));
                }
            }
            ++debug_counts_[is_bounds ? kBounds : kClips];
        }
    }

    if ((debug_flags_ & DEBUG_DRAW_BONES) != 0) {
        const BoneStyle style = bone_style();
        for (std::uint32_t node = 0; node < character.node_count(); ++node) {
            const vecto_runtime::NodeRecord record = character.node(node);
            if (record.kind != static_cast<std::uint32_t>(vecto_runtime::NodeKind::bone) || record.length <= 0.0f) {
                continue;
            }
            double carried[6];
            double joint[6];
            instance_->node_frames(node, carried, joint);
            const Vector2 origin(static_cast<float>(joint[4]), static_cast<float>(joint[5]));
            const Vector2 tip = apply(carried, record.length, 0.0);
            const Vector2 along = tip - origin;
            if (along.length() <= 0.0f) {
                continue;
            }
            // Bone2D's editor shape: a diamond from the joint to the tip, widest at a fifth.
            const Vector2 side = Vector2(-along.y, along.x).normalized() * style.width;
            PackedVector2Array shape;
            shape.push_back(origin);
            shape.push_back(origin + along * 0.2f + side);
            shape.push_back(tip);
            shape.push_back(origin + along * 0.2f - side);
            PackedColorArray colors;
            colors.push_back(style.color1);
            colors.push_back(style.color2);
            colors.push_back(style.color1);
            colors.push_back(style.color2);
            server->canvas_item_add_polygon(debug_item_, shape, colors);
            add_closed_line(*server, debug_item_, shape, style.outline);
            ++debug_counts_[kBones];
        }
    }

    if ((debug_flags_ & DEBUG_DRAW_POINTS) != 0) {
        for (std::uint32_t point = 0; point < character.attach_point_count(); ++point) {
            double frame[6];
            vecto_runtime::attach_point_frame(*instance_, point, frame);
            const Vector2 at(static_cast<float>(frame[4]), static_cast<float>(frame[5]));
            const Vector2 x_axis = Vector2(static_cast<float>(frame[0]), static_cast<float>(frame[1])).normalized();
            const Vector2 y_axis = Vector2(static_cast<float>(frame[2]), static_cast<float>(frame[3])).normalized();
            // Marker2D's cross: bright towards +X / +Y, darkened towards the negative axes.
            PackedVector2Array lines;
            PackedColorArray colors;
            const auto arm = [&](const Vector2& axis, const Color& color) {
                lines.push_back(at);
                lines.push_back(at + axis * kMarkerExtents);
                colors.push_back(color);
                lines.push_back(at);
                lines.push_back(at - axis * kMarkerExtents);
                colors.push_back(color.lerp(Color(0.0f, 0.0f, 0.0f), 0.5f));
            };
            arm(x_axis, kAxisX);
            arm(y_axis, kAxisY);
            server->canvas_item_add_multiline(debug_item_, lines, colors, kThinLine);
            ++debug_counts_[kPoints];
        }
    }
}

#endif  // DEBUG_ENABLED

}  // namespace vecto_godot
