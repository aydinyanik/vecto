#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/object_output.hpp"
#include "../geometry/generated_selection_geometry.hpp"
#include "../geometry/primitive_parts.hpp"

#include <unordered_map>

namespace vecto::core {

inline CanonicalPath output_points(const CanonicalPath& source) {
  CanonicalPath result;
  result.fill_rule = source.fill_rule;
  Point contour_start{};
  for (std::size_t index = 0; index < source.elements.size(); ++index) {
    const auto& element = source.elements[index];
    if (element.verb == PathVerb::close) continue;
    const auto point = element.points[element.verb == PathVerb::cubic ? 2 :
                                      element.verb == PathVerb::quadratic ? 1 : 0];
    if (element.verb == PathVerb::move) contour_start = point;
    // The closing segment may explicitly repeat the first anchor. A close
    // command itself never introduces another point.
    else if (index + 1 < source.elements.size() && source.elements[index + 1].verb == PathVerb::close &&
             point == contour_start) continue;
    const auto first = result.elements.size();
    result.elements.push_back({PathVerb::move, {point, {}, {}}});
    inherit_selection(source, index, result, first);
    for (const auto& anchor : source.point_anchors)
      if (index >= anchor.first && index < anchor.end)
        result.point_anchors.push_back({anchor.anchor, first, first + 1});
    if (first == 0) result.bounds = {point.x, point.y, 0.0, 0.0};
    else {
      const auto right = std::max(result.bounds.x + result.bounds.width, point.x);
      const auto bottom = std::max(result.bounds.y + result.bounds.height, point.y);
      result.bounds.x = std::min(result.bounds.x, point.x);
      result.bounds.y = std::min(result.bounds.y, point.y);
      result.bounds.width = right - result.bounds.x;
      result.bounds.height = bottom - result.bounds.y;
    }
  }
  return result;
}

// The enabled Outer/Inner Boundary and primitive part outputs of a non-Generate owner.
inline std::vector<std::string_view> published_object_parts(const Document& document, const Uuid& owner) {
  std::vector<std::string_view> keys;
  if (document.find_generate_modifier(owner)) return keys;
  for (const auto& output : kBoundaryOutputs)
    if (object_selection_enabled(document, owner, output.key)) keys.push_back(output.key);
  if (const auto* primitive = document.find_primitive(owner))
    for (const auto& output : primitive_part_outputs(primitive->kind))
      if (object_selection_enabled(document, owner, output.key)) keys.push_back(output.key);
  return keys;
}

// Contour nesting (shared with Path Outline) and primitive parts become spans on
// each path, only for the enabled outputs. Items sharing a path share the result.
inline void publish_object_parts(const Document& document, const Uuid& owner, std::span<DrawItem> items) {
  const auto keys = published_object_parts(document, owner);
  if (keys.empty()) return;
  const auto wanted = [&](std::string_view key) { return std::ranges::find(keys, key) != keys.end(); };
  const auto* primitive = document.find_primitive(owner);
  std::unordered_map<const CanonicalPath*, std::shared_ptr<const CanonicalPath>> published;
  for (auto& item : items) {
    if (!item.path || item.path->elements.empty()) continue;
    auto& shared = published[item.path.get()];
    if (!shared) {
      auto path = *item.path;
      // Publishing can run again on its own output; the spans are recomputed, not added twice.
      std::erase_if(path.selections, [&](const auto& span) { return span.selection.owner == owner && wanted(span.selection.key); });
      if (wanted("generated/outer_boundary") || wanted("generated/inner_boundary")) {
        geometry::select_band_boundaries(path, owner);
        std::erase_if(path.selections, [&](const auto& span) {
          return span.selection.owner == owner && span.selection.key.ends_with("_boundary") && !wanted(span.selection.key);
        });
      }
      if (primitive)
        for (const auto& part : primitive_parts(*primitive, path))
          if (wanted(part.key)) path.selections.push_back({{owner, std::string(part.key)}, part.first, part.end});
      shared = std::make_shared<const CanonicalPath>(std::move(path));
    }
    if (item.text_paint_plan && std::ranges::any_of(item.text_paint_plan->batches, [&](const auto& batch) {
          return batch.path == item.path; })) {
      auto plan = std::make_shared<TextPaintPlan>(*item.text_paint_plan);
      for (auto& batch : plan->batches)
        if (batch.path == item.path) batch.path = shared;
      item.text_paint_plan = std::move(plan);
    }
    item.path = shared;
  }
}

inline void publish_object_selection(const Document& document, const Uuid& owner,
                                      std::span<DrawItem> items) {
  const auto* object = document.object_of(owner);
  // Generate publishes its semantic Result separately from retained originals.
  if (!object || !object->enabled || document.find_generate_modifier(owner)) return;
  if (object_selection_enabled(document, owner, "generated/result")) {
    const SelectionSetRef result{owner, "generated/result"};
    for (auto& item : items)
      if (std::ranges::find(item.instance_selections, result) == item.instance_selections.end())
        item.instance_selections.push_back(result);
  }
  publish_object_parts(document, owner, items);
}

// False when apply_object_output leaves every item unchanged.
inline bool object_output_applies(const Document& document, const Uuid& owner) {
  const auto* object = document.object_of(owner);
  if (!object || !object->enabled) return false;
  return (!document.find_generate_modifier(owner) &&
          (object_selection_enabled(document, owner, "generated/result") ||
           !published_object_parts(document, owner).empty())) ||
      (object->geometry_output == GeometryOutput::points_only &&
       supports_geometry_output(document, owner));
}

inline void apply_object_output(const Document& document, const Uuid& owner,
                                std::span<DrawItem> items) {
  publish_object_selection(document, owner, items);
  const auto* object = document.object_of(owner);
  if (!object || !object->enabled || object->geometry_output != GeometryOutput::points_only ||
      !supports_geometry_output(document, owner)) return;
  const auto* generate = document.find_generate_modifier(owner);
  const bool retain_loom_inputs = generate && (generate->kind == GenerateModifierKind::point_loom ||
      generate->kind == GenerateModifierKind::edge_highlight);
  std::unordered_map<const CanonicalPath*, std::shared_ptr<const CanonicalPath>> converted;
  for (auto& item : items) {
    if (retain_loom_inputs && item.source != owner) continue;
    if (!item.path) continue;
    if (!path_has_only_points(*item.path)) {
      auto& points = converted[item.path.get()];
      if (!points) points = std::make_shared<const CanonicalPath>(output_points(*item.path));
      item.path = points;
    }
    item.local_bounds = item.path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.visual_bounds = item.transformed_bounds;
    // These caches contain curves/glyphs rather than the published point geometry.
    item.text_layout.reset();
    item.text_paint_plan.reset();
    item.appearance_layers.clear();
    item.image_key.clear();
    item.image_pixels.reset();
  }
}

}  // namespace vecto::core
