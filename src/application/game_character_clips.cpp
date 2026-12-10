// GAME-034: bounds, clips and attach points of a Game Character export
// (include/vecto/application/game_character_clips.hpp, runtime/spec/format.md section 23).
#include "vecto/application/game_character_clips.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto_runtime/clip_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace vecto::application {
namespace {

using core::Document;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;
namespace runtime = vecto_runtime;

GameCharacterRow* row_of(GameCharacterPlan& plan, const Uuid& id) {
  const auto found = std::ranges::find(plan.rows, id.text(), &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

void add_row(const Document& document, GameCharacterPlan& plan, const Uuid& id, std::string feature, Status status,
             std::string reason, const std::set<std::string>& excluded) {
  GameCharacterRow value;
  value.id = id.text();
  value.source = id;
  value.name = std::string(document.name_of(id));
  value.feature = std::move(feature);
  value.status = status;
  value.reason = std::move(reason);
  value.excluded = excluded.contains(value.id);
  plan.rows.push_back(std::move(value));
}

// The object's own vector outline in its local frame: a path's curves (with live corners) or a
// shape's outline; nullopt for anything else (text, images, groups).
std::optional<core::CanonicalPath> outline_of(const Document& document, const Uuid& id) {
  if (const auto* path = document.find_path(id)) return core::evaluate_live_path_corners(*path);
  if (const auto* primitive = document.find_primitive(id)) return core::make_primitive_path(*primitive);
  return std::nullopt;
}

// Every contour ends with a close.
bool closed(const core::CanonicalPath& path) noexcept {
  bool open = false;
  bool any = false;
  for (const auto& element : path.elements) {
    if (element.verb == core::PathVerb::move) {
      if (open) return false;
      open = true;
      any = true;
    } else if (element.verb == core::PathVerb::close) {
      open = false;
    }
  }
  return any && !open;
}

double distance(Point a, Point b) noexcept { return std::hypot(a.x - b.x, a.y - b.y); }

Point lerp(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

// Flattens the path into closed contours (within `tolerance` of the curves), each point mapped
// by `map`. Repeated points are dropped; contours with fewer than three points are left out.
std::vector<std::vector<Point>> flatten(const core::CanonicalPath& path, core::AffineTransform map, double tolerance) {
  std::vector<std::vector<Point>> contours;
  std::vector<Point> current;
  Point last{};
  const auto push = [&](Point local) {
    const Point point = core::transform_point(map, local);
    if (current.empty() || distance(current.back(), point) > 1e-9) current.push_back(point);
  };
  const auto finish = [&] {
    if (current.size() > 1 && distance(current.front(), current.back()) <= 1e-9) current.pop_back();
    if (current.size() >= 3) contours.push_back(std::move(current));
    current.clear();
  };
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case core::PathVerb::move:
        finish();
        last = element.points[0];
        push(last);
        break;
      case core::PathVerb::line:
        last = element.points[0];
        push(last);
        break;
      case core::PathVerb::quadratic: {
        const Point c = element.points[0];
        const Point end = element.points[1];
        const double bend = distance({last.x - 2 * c.x + end.x, last.y - 2 * c.y + end.y}, {});
        const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(bend / (4 * tolerance)))), 1, 256);
        for (int step = 1; step <= steps; ++step) {
          const double t = static_cast<double>(step) / steps;
          push(lerp(lerp(last, c, t), lerp(c, end, t), t));
        }
        last = end;
        break;
      }
      case core::PathVerb::cubic: {
        const Point c1 = element.points[0];
        const Point c2 = element.points[1];
        const Point end = element.points[2];
        const double bend = std::max(distance({last.x - 2 * c1.x + c2.x, last.y - 2 * c1.y + c2.y}, {}),
                                     distance({c1.x - 2 * c2.x + end.x, c1.y - 2 * c2.y + end.y}, {}));
        const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(0.75 * bend / tolerance))), 1, 256);
        for (int step = 1; step <= steps; ++step) {
          const double t = static_cast<double>(step) / steps;
          const Point a = lerp(last, c1, t);
          const Point b = lerp(c1, c2, t);
          const Point d = lerp(c2, end, t);
          push(lerp(lerp(a, b, t), lerp(b, d, t), t));
        }
        last = end;
        break;
      }
      case core::PathVerb::close:
        finish();
        break;
    }
  }
  finish();
  return contours;
}

// The map from the object's local frame into the runtime frame of plan node `node` (its Vecto
// frame moved to its pivot, as the atlas places cutouts).
std::optional<core::AffineTransform> to_node(const Document& document, const GameCharacterNode& node, const Uuid& id) {
  const auto object = document.world_matrix(id);
  const auto frame = document.world_matrix(node.id);
  if (!object || !frame) return std::nullopt;
  const auto inverse = core::inverse(core::compose(*frame, core::AffineTransform{1, 0, 0, 1, node.origin.x, node.origin.y}));
  if (!inverse) return std::nullopt;
  return core::compose(*inverse, *object);
}

std::size_t point_count(const std::vector<std::vector<Point>>& contours) noexcept {
  std::size_t count = 0;
  for (const auto& contour : contours) count += contour.size();
  return count;
}

// Every track of `id` in any animation source or on the timeline.
template <class Visit>
void for_each_track(const Document& document, const Uuid& id, Visit visit) {
  for (const auto& source : document.animation_sources())
    for (const auto& track : source.tracks)
      if (track.owner == id) visit(track);
  for (const auto& track : document.base_animation_tracks())
    if (track.owner == id) visit(track);
}

// Something inside `id` moves or changes on its own: a Bone, a Group or a Drawing Layer.
bool moving_content(const Document& document, const Uuid& id) {
  const auto* children = document.children_of(id);
  if (!children) return false;
  return std::ranges::any_of(*children, [&](const Uuid& child) {
    return document.find_group(child) != nullptr || moving_content(document, child);
  });
}

bool visible_children(const Document& document, const Uuid& id) {
  const auto* children = document.children_of(id);
  return children && std::ranges::any_of(*children, [&](const Uuid& child) {
    return document.visibility_of(child) != core::Visibility::off && document.enabled_of(child) != false;
  });
}

std::string clipped_names(const Document& document, const Uuid& id) {
  std::vector<std::string> names;
  if (const auto* children = document.children_of(id))
    for (const auto& child : *children)
      if (document.visibility_of(child) != core::Visibility::off && document.enabled_of(child) != false)
        names.emplace_back(document.name_of(child));
  if (names.size() == 1) return names[0];
  if (names.size() == 2) return names[0] + " and " + names[1];
  return names[0] + ", " + names[1] + " and " + std::to_string(names.size() - 2) + " more";
}

}  // namespace

bool plan_game_character_guide(const Document& document, GameCharacterPlan& plan, const Uuid& id, std::size_t node,
                               const std::set<std::string>& excluded) {
  const auto* object = document.object_of(id);
  if (!object || !object->guide) return false;
  const auto outline = outline_of(document, id);
  if (!outline || !closed(*outline)) {
    add_row(document, plan, id, "Guide", Status::not_in_output,
            outline ? "An open Guide path: guides are left out of exports. Only a closed Guide path becomes bounds."
                    : "Guides are left out of exports. Only a closed Guide path becomes bounds.",
            excluded);
    return true;
  }
  add_row(document, plan, id, "Bounds", Status::live, "A closed Guide path: answers hit tests in the game; not drawn.",
          excluded);
  if (plan.rows.back().excluded) return true;
  const auto map = to_node(document, plan.nodes[node], id);
  GameCharacterShape shape;
  shape.id = id;
  shape.name = std::string(document.name_of(id));
  shape.node = node;
  shape.even_odd = outline->fill_rule == core::FillRule::even_odd;
  if (map) shape.contours = flatten(*outline, *map, plan.settings.tolerance);
  if (shape.contours.empty()) {
    auto& row = plan.rows.back();
    row.status = Status::not_in_output;
    row.reason = "This Guide path encloses no area, so it cannot answer hit tests.";
    return true;
  }
  plan.clips.shapes.push_back(std::move(shape));
  return true;
}

void plan_game_character_attach_point(const Document& document, GameCharacterPlan& plan, const Uuid& id,
                                      std::size_t node) {
  // D12: every Null, Nulls with children (Groups) included; the root stays out.
  const auto* group = document.find_group(id);
  if (!group || id == plan.root || !core::plain_null(*group)) return;
  auto* row = row_of(plan, id);
  if (!row || row->status != Status::live || row->excluded) return;
  // Attach point names stay unique (format.md 23): the planner already refuses two Bones or Groups
  // of one name.
  // A Group (a Null with children) keeps its "Group" label; its reason says it can be followed.
  const auto* children = document.children_of(id);
  if (!children || children->empty()) row->feature = "Attach point";
  row->reason = "A follower node in the game can follow it by the name " + std::string(document.name_of(id)) + ".";
  plan.clips.points.push_back({id, std::string(document.name_of(id)), node});
}

GameCharacterClipVerdict game_character_clip_verdict(const Document& document, const GameCharacterPlan& plan,
                                                     const Uuid& id) {
  const auto* object = document.object_of(id);
  if (!object || !object->clip_children || !document.supports_child_clipping(id) || !visible_children(document, id))
    return {};
  bool keyed_switch = false;
  bool keyed_shape = false;
  for_each_track(document, id, [&](const core::AnimationTrack& track) {
    keyed_switch = keyed_switch || track.property == core::kNodeClipChildren;
    keyed_shape = keyed_shape || (!track.property.starts_with("transform.") && !track.property.starts_with("node.") &&
                                  !track.property.starts_with("appearance."));
  });
  using Kind = GameCharacterClipKind;
  if (keyed_switch)
    return {Kind::refused, "Clip children is keyed. A game clip stays on or off; remove the keys or clear this row."};
  if (keyed_shape)
    return {Kind::refused, "The mask's path is keyed. A game clip must keep its shape. Remove the keys or clear this row."};
  if (!moving_content(document, id))
    return {Kind::converted, "Clip and content move together; clipped into the image."};
  if (!outline_of(document, id))
    return {Kind::refused, "Only a path or a shape can clip moving parts in a game. Convert the mask to a path."};
  for (auto parent = document.parent_of(id); parent && *parent != plan.root; parent = document.parent_of(*parent))
    if (std::ranges::any_of(plan.parts, [&](const GameCharacterPart& part) { return part.clip_mask && part.id == *parent; }))
      return {Kind::refused, "This clip is inside another clip. A game clips each part by one mask; move it out."};
  return {Kind::live, "Clip children: clips " + clipped_names(document, id) + " in the game."};
}

GameCharacterNode game_character_mask_node(const Document& document, const GameCharacterPlan& plan, const Uuid& id,
                                           std::size_t parent, std::string& problem) {
  const auto& transform = *document.transform_of(id);
  GameCharacterNode node;
  node.id = id;
  node.name = std::string(document.name_of(id));
  node.parent = parent;
  node.kind = GameCharacterNodeKind::group;
  // As the planner's own nodes: the runtime origin is the Vecto pivot.
  const auto shift = plan.nodes[parent].origin;
  const auto local = core::decompose(core::affine_from(transform), transform.origin);
  const bool exact = local && !local->affine;
  const auto rest = exact ? *local : transform;
  node.x = rest.position.x - shift.x;
  node.y = rest.position.y - shift.y;
  node.rotation = rest.rotation;
  node.scale_x = rest.scale.x;
  node.scale_y = rest.scale.y;
  node.origin = transform.origin;
  node.key_offset = {rest.position.x - transform.position.x, rest.position.y - transform.position.y};
  node.keys_exact = std::abs(rest.rotation - transform.rotation) < 1e-9 &&
      std::abs(rest.scale.x - transform.scale.x) < 1e-12 && std::abs(rest.scale.y - transform.scale.y) < 1e-12;
  if (!exact) problem = "The mask's transform has skew. A game node has position, rotation and scale only. Reset the skew.";
  return node;
}

void finish_game_character_clip(const Document& document, GameCharacterPlan& plan, const Uuid& id, std::size_t node,
                                std::size_t first_part) {
  GameCharacterShape shape;
  shape.id = id;
  shape.name = std::string(document.name_of(id));
  shape.node = node;
  shape.clip = true;
  for (auto part = first_part; part < plan.parts.size(); ++part) shape.parts.push_back(part);
  const auto outline = outline_of(document, id);
  const auto map = to_node(document, plan.nodes[node], id);
  if (outline && map) {
    shape.even_odd = outline->fill_rule == core::FillRule::even_odd;
    // Coarser flattening until the mask fits the game's limit.
    double tolerance = plan.settings.tolerance;
    for (int attempt = 0; attempt < 8; ++attempt, tolerance *= 2) {
      shape.contours = flatten(*outline, *map, tolerance);
      if (point_count(shape.contours) <= kGameCharacterMaximumClipPoints) break;
    }
  }
  auto* row = row_of(plan, id);
  const auto refuse = [&](std::string reason) {
    if (row && row->status != Status::refused) {
      row->status = Status::refused;
      row->reason = std::move(reason);
    }
  };
  if (shape.contours.empty()) return refuse("The mask encloses no area, so it would hide everything inside it.");
  if (point_count(shape.contours) > kGameCharacterMaximumClipPoints)
    return refuse("The mask has too many corners for a game clip (more than 64 points). Simplify its path.");
  if (shape.parts.empty()) {
    if (row && row->status == Status::live) {
      row->status = Status::not_in_output;
      row->reason = "Nothing inside this clip is exported.";
    }
    return;
  }
  // Clips come before bounds in the format's shape table.
  const auto bounds = std::ranges::find_if(plan.clips.shapes, [](const GameCharacterShape& s) { return !s.clip; });
  plan.clips.shapes.insert(bounds, std::move(shape));
}

bool game_character_clip_scope(const GameCharacterPlan& plan, const core::EvaluatedPaintScope& scope) {
  const bool only_clip = (scope.clip || scope.shape_clip) && scope.filters.empty() && scope.opacity == 1.0 &&
      !scope.pattern && !scope.filter_layer && !scope.reaches_artwork &&
      (scope.blend_mode == core::BlendMode::pass_through || scope.blend_mode == core::BlendMode::normal);
  return only_clip && std::ranges::any_of(plan.clips.shapes, [&](const GameCharacterShape& shape) {
    return shape.clip && shape.id == scope.owner;
  });
}

std::string add_game_character_clips(const GameCharacterPlan& plan, std::string json) {
  if (plan.clips.empty()) return json;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error)) throw std::runtime_error("The character JSON cannot be read: " + error);
  std::unordered_map<std::string, std::uint32_t> nodes, slots;
  for (std::uint32_t index = 0; index < data.nodes.size(); ++index) nodes.emplace(std::string(data.text(data.nodes[index].id)), index);
  for (std::uint32_t index = 0; index < data.slots.size(); ++index) slots.emplace(std::string(data.text(data.slots[index].id)), index);
  for (const auto& shape : plan.clips.shapes) {
    const auto node = nodes.find(plan.nodes[shape.node].id.text());
    if (node == nodes.end()) continue;
    runtime::ShapeRecord record{};
    record.id = data.intern(shape.id.text());
    record.name = data.intern(shape.name);
    record.node = node->second;
    record.kind = static_cast<std::uint32_t>(shape.clip ? runtime::ShapeKind::clip : runtime::ShapeKind::bounds);
    record.fill_rule = static_cast<std::uint32_t>(shape.even_odd ? runtime::ShapeFillRule::even_odd
                                                                 : runtime::ShapeFillRule::non_zero);
    record.first_slot = static_cast<std::uint32_t>(data.clip_slots.size());
    std::vector<std::uint32_t> clipped;
    for (const auto part : shape.parts)
      if (const auto slot = slots.find(plan.parts[part].id.text()); slot != slots.end()) clipped.push_back(slot->second);
    std::ranges::sort(clipped);
    if (shape.clip && clipped.empty()) continue;  // nothing it clips reached the file (empty parts)
    for (const auto slot : clipped) data.clip_slots.push_back({slot});
    record.slot_count = static_cast<std::uint32_t>(clipped.size());
    record.first_contour = static_cast<std::uint32_t>(data.shape_contours.size());
    for (const auto& contour : shape.contours) {
      data.shape_contours.push_back({static_cast<std::uint32_t>(data.shape_points.size()),
                                     static_cast<std::uint32_t>(contour.size())});
      for (const auto& point : contour)
        data.shape_points.push_back({static_cast<float>(point.x), static_cast<float>(point.y)});
    }
    record.contour_count = static_cast<std::uint32_t>(shape.contours.size());
    data.shapes.push_back(record);
  }
  for (const auto& point : plan.clips.points) {
    const auto node = nodes.find(plan.nodes[point.node].id.text());
    if (node == nodes.end()) continue;
    data.attach_points.push_back({data.intern(point.id.text()), data.intern(point.name), node->second});
  }
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
