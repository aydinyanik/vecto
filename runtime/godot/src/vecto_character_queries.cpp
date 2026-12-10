// GAME-052: queries game code makes on a VectoCharacter: its nodes and Bones, their transforms
// in the last pose, bounds, and hit tests against what the pose draws (runtime/spec/format.md
// section 19). Spaces are described in vecto_character.hpp.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace vecto_godot {

namespace {

std::string utf8(const godot::String& text) {
    const godot::CharString bytes = text.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

godot::String text(std::string_view value) {
    return godot::String::utf8(value.data(), static_cast<int>(value.size()));
}

// A 2D affine map in double precision: x' = a x + c y + tx, y' = b x + d y + ty.
struct Frame {
    double a = 1;
    double b = 0;
    double c = 0;
    double d = 1;
    double tx = 0;
    double ty = 0;
};

Frame frame_of(const double values[6]) {
    return Frame{values[0], values[1], values[2], values[3], values[4], values[5]};
}

Frame multiply(const Frame& p, const Frame& q) {
    return Frame{p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d,
                 p.b * q.c + p.d * q.d, p.a * q.tx + p.c * q.ty + p.tx, p.b * q.tx + p.d * q.ty + p.ty};
}

Frame inverse(const Frame& f) {
    const double determinant = f.a * f.d - f.b * f.c;
    if (determinant == 0.0 || !std::isfinite(determinant)) {
        return Frame{};
    }
    const double a = f.d / determinant;
    const double b = -f.b / determinant;
    const double c = -f.c / determinant;
    const double d = f.a / determinant;
    return Frame{a, b, c, d, -(a * f.tx + c * f.ty), -(b * f.tx + d * f.ty)};
}

godot::Transform2D to_transform(const Frame& f) {
    return godot::Transform2D(godot::Vector2(static_cast<float>(f.a), static_cast<float>(f.b)),
                              godot::Vector2(static_cast<float>(f.c), static_cast<float>(f.d)),
                              godot::Vector2(static_cast<float>(f.tx), static_cast<float>(f.ty)));
}

godot::Rect2 transformed_rect(const godot::Transform2D& transform, const Bounds& bounds) {
    if (bounds.empty) {
        return godot::Rect2();
    }
    const godot::Vector2 corners[4] = {
        transform.xform(godot::Vector2(bounds.min_x, bounds.min_y)),
        transform.xform(godot::Vector2(bounds.max_x, bounds.min_y)),
        transform.xform(godot::Vector2(bounds.max_x, bounds.max_y)),
        transform.xform(godot::Vector2(bounds.min_x, bounds.max_y)),
    };
    godot::Rect2 rect(corners[0], godot::Vector2());
    for (const godot::Vector2& corner : corners) {
        rect = rect.expand(corner);
    }
    return rect;
}

// Inside or on the edge of the triangle (either winding).
bool in_triangle(double px, double py, const vecto_runtime::Vertex& p0, const vecto_runtime::Vertex& p1,
                 const vecto_runtime::Vertex& p2) {
    const double d1 = (px - p1.x) * (p0.y - p1.y) - (p0.x - p1.x) * (py - p1.y);
    const double d2 = (px - p2.x) * (p1.y - p2.y) - (p1.x - p2.x) * (py - p2.y);
    const double d3 = (px - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (py - p0.y);
    const bool negative = d1 < 0.0 || d2 < 0.0 || d3 < 0.0;
    const bool positive = d1 > 0.0 || d2 > 0.0 || d3 > 0.0;
    return !(negative && positive);
}

}  // namespace

void VectoCharacter::bind_query_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    BIND_ENUM_CONSTANT(SPACE_LOCAL);
    BIND_ENUM_CONSTANT(SPACE_CHARACTER);
    BIND_ENUM_CONSTANT(SPACE_NODE);
    BIND_ENUM_CONSTANT(SPACE_GLOBAL);
    ClassDB::bind_method(D_METHOD("get_character_node_count"), &VectoCharacter::get_character_node_count);
    ClassDB::bind_method(D_METHOD("get_character_node_names"), &VectoCharacter::get_character_node_names);
    ClassDB::bind_method(D_METHOD("get_bone_names"), &VectoCharacter::get_bone_names);
    ClassDB::bind_method(D_METHOD("get_character_node_index", "node_name"),
                         &VectoCharacter::get_character_node_index);
    ClassDB::bind_method(D_METHOD("get_character_node_parent", "node"), &VectoCharacter::get_character_node_parent);
    ClassDB::bind_method(D_METHOD("is_bone", "node"), &VectoCharacter::is_bone);
    ClassDB::bind_method(D_METHOD("get_bone_length", "node"), &VectoCharacter::get_bone_length);
    ClassDB::bind_method(D_METHOD("get_bone_transform", "node", "space"), &VectoCharacter::get_bone_transform,
                         DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("get_bone_tip", "node", "space"), &VectoCharacter::get_bone_tip,
                         DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("character_to_node", "point"), &VectoCharacter::character_to_node);
    ClassDB::bind_method(D_METHOD("node_to_character", "point"), &VectoCharacter::node_to_character);
    ClassDB::bind_method(D_METHOD("get_character_to_node_transform"),
                         &VectoCharacter::get_character_to_node_transform);
    ClassDB::bind_method(D_METHOD("get_rest_bounds", "space"), &VectoCharacter::get_rest_bounds, DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("get_culling_rect", "space"), &VectoCharacter::get_culling_rect,
                         DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("hit_test", "point", "space"), &VectoCharacter::hit_test, DEFVAL(SPACE_NODE));
    ClassDB::bind_method(D_METHOD("hit_test_all", "point", "space"), &VectoCharacter::hit_test_all,
                         DEFVAL(SPACE_NODE));
}

// The node a query names: a String (or StringName) is a node name, an int a node index.
std::uint32_t VectoCharacter::node_from(const godot::Variant& node) {
    if (!ensure_instance()) {
        return vecto_runtime::kNone;
    }
    const vecto_runtime::Character& character = instance_->character();
    const godot::Variant::Type type = node.get_type();
    if (type == godot::Variant::INT) {
        const int64_t index = node;
        if (index >= 0 && index < static_cast<int64_t>(character.node_count())) {
            return static_cast<std::uint32_t>(index);
        }
    } else if (type == godot::Variant::STRING || type == godot::Variant::STRING_NAME) {
        const std::uint32_t index = character.find_node(utf8(node.stringify()));
        if (index != vecto_runtime::kNone) {
            return index;
        }
    }
    godot::UtilityFunctions::push_warning("VectoCharacter: the character has no node ", node, ".");
    return vecto_runtime::kNone;
}

// Character space to `space` (SPACE_LOCAL is treated as SPACE_NODE here).
godot::Transform2D VectoCharacter::character_to_space(int space) const {
    if (space == SPACE_CHARACTER) {
        return godot::Transform2D();
    }
    const godot::Transform2D flip = get_character_to_node_transform();
    if (space == SPACE_GLOBAL) {
        return (is_inside_tree() ? get_global_transform() : get_transform()) * flip;
    }
    return flip;
}

int VectoCharacter::get_character_node_count() {
    return ensure_instance() ? static_cast<int>(instance_->character().node_count()) : 0;
}

godot::PackedStringArray VectoCharacter::get_character_node_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.node_count(); ++index) {
        names.push_back(text(character.string(character.node(index).name)));
    }
    return names;
}

godot::PackedStringArray VectoCharacter::get_bone_names() {
    godot::PackedStringArray names;
    if (!ensure_instance()) {
        return names;
    }
    const vecto_runtime::Character& character = instance_->character();
    for (std::uint32_t index = 0; index < character.node_count(); ++index) {
        if (character.node(index).kind == static_cast<std::uint32_t>(vecto_runtime::NodeKind::bone)) {
            names.push_back(text(character.string(character.node(index).name)));
        }
    }
    return names;
}

int VectoCharacter::get_character_node_index(const godot::String& node_name) {
    if (!ensure_instance()) {
        return -1;
    }
    const std::uint32_t index = instance_->character().find_node(utf8(node_name));
    return index == vecto_runtime::kNone ? -1 : static_cast<int>(index);
}

int VectoCharacter::get_character_node_parent(const godot::Variant& node) {
    const std::uint32_t index = node_from(node);
    if (index == vecto_runtime::kNone) {
        return -1;
    }
    const std::uint32_t parent = instance_->character().node(index).parent;
    return parent == vecto_runtime::kNone ? -1 : static_cast<int>(parent);
}

bool VectoCharacter::is_bone(const godot::Variant& node) {
    const std::uint32_t index = node_from(node);
    return index != vecto_runtime::kNone &&
           instance_->character().node(index).kind == static_cast<std::uint32_t>(vecto_runtime::NodeKind::bone);
}

double VectoCharacter::get_bone_length(const godot::Variant& node) {
    const std::uint32_t index = node_from(node);
    return index == vecto_runtime::kNone ? 0.0 : static_cast<double>(instance_->character().node(index).length);
}

godot::Transform2D VectoCharacter::get_bone_transform(const godot::Variant& node, int space) {
    const std::uint32_t index = node_from(node);
    if (index == vecto_runtime::kNone || !evaluate()) {
        return godot::Transform2D();
    }
    double carried[6];
    double joint[6];
    instance_->node_frames(index, carried, joint);
    if (space != SPACE_LOCAL) {
        return character_to_space(space) * to_transform(frame_of(joint));
    }
    // Relative to the frame the parent gives: its joint frame for a Bone under a Bone, its
    // carried frame otherwise (runtime/spec/format.md section 9).
    const vecto_runtime::Character& character = instance_->character();
    const vecto_runtime::NodeRecord record = character.node(index);
    if (record.parent == vecto_runtime::kNone) {
        return to_transform(frame_of(joint));
    }
    double parent_carried[6];
    double parent_joint[6];
    instance_->node_frames(record.parent, parent_carried, parent_joint);
    const auto bone = static_cast<std::uint32_t>(vecto_runtime::NodeKind::bone);
    const bool bone_under_bone = record.kind == bone && character.node(record.parent).kind == bone;
    const Frame parent = frame_of(bone_under_bone ? parent_joint : parent_carried);
    return to_transform(multiply(inverse(parent), frame_of(joint)));
}

godot::Vector2 VectoCharacter::get_bone_tip(const godot::Variant& node, int space) {
    const std::uint32_t index = node_from(node);
    if (index == vecto_runtime::kNone || !evaluate()) {
        return godot::Vector2();
    }
    double carried[6];
    double joint[6];
    instance_->node_frames(index, carried, joint);
    // The carried frame's X axis is the joint's times the stretch.
    const double length = instance_->character().node(index).length;
    const double x = carried[0] * length + carried[4];
    const double y = carried[1] * length + carried[5];
    const godot::Vector2 tip(static_cast<float>(x), static_cast<float>(y));
    if (space != SPACE_LOCAL) {
        return character_to_space(space).xform(tip);
    }
    const godot::Transform2D joint_frame = to_transform(frame_of(joint));
    const godot::Transform2D local = get_bone_transform(node, SPACE_LOCAL);
    // The tip in the parent's frame: local * (joint^-1 * tip).
    return local.xform(joint_frame.affine_inverse().xform(tip));
}

godot::Vector2 VectoCharacter::character_to_node(const godot::Vector2& point) const {
    return godot::Vector2(static_cast<float>(point.x * flip_x()), static_cast<float>(point.y * flip_y()));
}

godot::Vector2 VectoCharacter::node_to_character(const godot::Vector2& point) const {
    // The flip is its own inverse.
    return character_to_node(point);
}

godot::Transform2D VectoCharacter::get_character_to_node_transform() const {
    return godot::Transform2D(godot::Vector2(static_cast<float>(flip_x()), 0.0f),
                              godot::Vector2(0.0f, static_cast<float>(flip_y())), godot::Vector2());
}

godot::Rect2 VectoCharacter::get_rest_bounds(int space) {
    if (!ensure_instance()) {
        return godot::Rect2();
    }
    const vecto_runtime::InfoRecord info = instance_->character().info();
    Bounds bounds;
    bounds.add(info.bounds_x, info.bounds_y);
    bounds.add(info.bounds_x + info.bounds_width, info.bounds_y + info.bounds_height);
    return transformed_rect(character_to_space(space), bounds);
}

godot::Rect2 VectoCharacter::get_culling_rect(int space) {
    if (!ensure_instance()) {
        return godot::Rect2();
    }
    return transformed_rect(character_to_space(space), reach_);
}

godot::Dictionary VectoCharacter::hit_test(const godot::Vector2& point, int space) {
    const godot::Array hits = hit_test_all(point, space);
    if (hits.is_empty()) {
        return godot::Dictionary();
    }
    const godot::Dictionary topmost = hits[0];
    return topmost;
}

godot::Array VectoCharacter::hit_test_all(const godot::Vector2& point, int space) {
    godot::Array hits;
    if (!evaluate()) {
        return hits;
    }
    const godot::Vector2 at = character_to_space(space).affine_inverse().xform(point);
    const vecto_runtime::Character& character = instance_->character();
    const auto vertices = pose_.vertices();
    const auto indices = pose_.indices();
    const auto draws = pose_.draws();
    std::uint32_t last_slot = vecto_runtime::kNone;
    // Back to front in the pose, so the topmost draw is the last one.
    for (std::size_t item = draws.size(); item-- > 0;) {
        const vecto_runtime::DrawItem& draw = draws[item];
        if (draw.slot == last_slot) {
            continue;
        }
        bool hit = false;
        for (std::uint32_t corner = 0; corner + 2 < draw.index_count && !hit; corner += 3) {
            const vecto_runtime::Vertex& p0 = vertices[indices[draw.first_index + corner]];
            const vecto_runtime::Vertex& p1 = vertices[indices[draw.first_index + corner + 1]];
            const vecto_runtime::Vertex& p2 = vertices[indices[draw.first_index + corner + 2]];
            if (p0.a <= 0.0f && p1.a <= 0.0f && p2.a <= 0.0f) {
                continue;
            }
            hit = in_triangle(at.x, at.y, p0, p1, p2);
        }
        if (!hit || !inside_clip(draw.slot, at)) {  // GAME-034: a clipped slot draws only inside its clip
            continue;
        }
        last_slot = draw.slot;
        godot::Dictionary entry;
        entry["slot"] = text(character.string(character.slot(draw.slot).name));
        entry["slot_index"] = static_cast<int64_t>(draw.slot);
        entry["attachment"] = text(character.string(character.attachment(draw.attachment).name));
        entry["attachment_index"] = static_cast<int64_t>(draw.attachment);
        entry["kind"] = "drawn";
        hits.push_back(entry);
    }
    append_bounds_hits(hits, at);  // GAME-034
    return hits;
}

}  // namespace vecto_godot
