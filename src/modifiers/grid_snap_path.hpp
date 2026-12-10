#pragma once
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "path_field_influence.hpp"
#include "grid_snap_positions.hpp"

namespace vecto::core {

inline BendEvaluationResult evaluate_grid_snap_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    const BendEvaluationContext& context) {
  if (!valid_deformer_intent(intent))
    return {input, "Grid Snap parameters are invalid", 0, true};
  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = input->fill_rule;
  output->elements.reserve(input->elements.size());
  std::vector<std::size_t> remap(input->elements.size());
  GridSnapPositions positions;
  const bool points_only = path_has_only_points(*input);
  if (points_only && intent.grid_snap_fuse) positions.reserve(input->elements.size());
  PathFieldInfluence influence{context, *input, &intent};
  Point previous{}, snapped_previous{}, start{}, snapped_start{};
  std::size_t contour{};
  for (std::size_t i = 0; i < input->elements.size(); ++i) {
    auto element = input->elements[i];
    influence.element(i);
    if (element.verb == PathVerb::close) {
      remap[i] = output->elements.size();
      output->elements.push_back(element);
      previous = start; snapped_previous = snapped_start;
      continue;
    }
    const std::size_t endpoint = element.verb == PathVerb::cubic ? 2 :
        element.verb == PathVerb::quadratic ? 1 : 0;
    const auto point = element.points[endpoint];
    const auto snapped = grid_snap_point(point, intent);
    const double weight = influence.amount(point);
    const Point mapped{std::lerp(point.x, snapped.x, weight),
                       std::lerp(point.y, snapped.y, weight)};
    if (!is_finite(mapped.x) || !is_finite(mapped.y))
      return {input, "Grid Snap produced a non-finite point", 0, true};
    const Point delta{mapped.x - point.x, mapped.y - point.y};
    const Point prior_delta{snapped_previous.x - previous.x, snapped_previous.y - previous.y};
    if (element.verb == PathVerb::cubic) {
      element.points[0].x += prior_delta.x; element.points[0].y += prior_delta.y;
      element.points[1].x += delta.x; element.points[1].y += delta.y;
    } else if (element.verb == PathVerb::quadratic) {
      element.points[0].x += (prior_delta.x + delta.x) * .5;
      element.points[0].y += (prior_delta.y + delta.y) * .5;
    }
    element.points[endpoint] = mapped;
    std::size_t destination = output->elements.size();
    if (intent.grid_snap_fuse && points_only) {
      destination = positions.try_emplace(mapped, destination).first->second;
    } else if (intent.grid_snap_fuse && element.verb != PathVerb::move &&
               !output->elements.empty()) {
      if (mapped == snapped_previous) destination = output->elements.size() - 1;
      // A closing line to the contour's first node is represented by Close itself.
      else if (element.verb == PathVerb::line && mapped == snapped_start &&
               i + 1 < input->elements.size() && input->elements[i + 1].verb == PathVerb::close)
        destination = contour;
    }
    remap[i] = destination;
    if (destination == output->elements.size()) output->elements.push_back(element);
    if (element.verb == PathVerb::move) {
      start = point; snapped_start = mapped; contour = destination;
    }
    previous = point; snapped_previous = mapped;
  }
  // Keep every source membership on its surviving endpoint, including fused nodes.
  const auto transport = [&](const auto& sources, auto& targets) {
    for (const auto& source : sources) {
      for (std::size_t i = source.first; i < std::min(source.end, remap.size()); ++i) {
        auto mapped = source; mapped.first = remap[i]; mapped.end = mapped.first + 1;
        if (!targets.empty()) {
          auto contiguous = mapped; contiguous.first = targets.back().first;
          contiguous.end = targets.back().end;
          if (contiguous == targets.back() && mapped.first >= targets.back().first &&
              mapped.first <= targets.back().end) {
            targets.back().end = std::max(targets.back().end, mapped.end); continue;
          }
        }
        targets.push_back(std::move(mapped));
      }
    }
  };
  transport(input->selections, output->selections);
  transport(input->point_anchors, output->point_anchors);
  bool first = true;
  for (const auto& element : output->elements) {
    const std::size_t count = element.verb == PathVerb::close ? 0 :
        element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2 : 1;
    for (std::size_t i = 0; i < count; ++i) {
      const auto p = element.points[i];
      if (!is_finite(p.x) || !is_finite(p.y))
        return {input, "Grid Snap produced a non-finite handle", 0, true};
      const Rect bounds{p.x, p.y, 0, 0};
      output->bounds = first ? bounds : united(output->bounds, bounds); first = false;
    }
  }
  return {std::move(output), {}, 0, false};
}
}  // namespace vecto::core
