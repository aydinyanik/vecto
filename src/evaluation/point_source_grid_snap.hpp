#pragma once
#include "effector_field_evaluator.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../modifiers/grid_snap_positions.hpp"

namespace vecto::core {

inline std::vector<const BendIntent*> point_source_grid_modifiers(
    const Document& document, const Uuid& source) {
  std::vector<const BendIntent*> modifiers;
  std::optional<Uuid> cursor = source;
  while (cursor) {
    const auto* wrapper = document.find_bend(*cursor);
    const bool child_scope = *cursor == source || wrapper || document.find_group(*cursor) ||
        document.find_boolean(*cursor) || document.find_generate_modifier(*cursor) ||
        document.find_blend(*cursor);
    if (child_scope) {
      if (const auto* children = document.children_of(*cursor))
        for (const auto& child : *children)
          if (const auto* modifier = document.find_bend(child);
              modifier && modifier->children.empty() && modifier->kind == DeformerKind::grid_snap)
            modifiers.push_back(modifier);
    }
    if (wrapper && wrapper->kind == DeformerKind::grid_snap)
      modifiers.push_back(wrapper);
    cursor = document.parent_of(*cursor);
  }
  return modifiers;
}

inline void apply_point_source_grid_snap(const EvalContext& eval, const Document& document, const Uuid& source,
    AffineTransform source_world, EvaluatedPointSource& output) {
  const auto modifiers = point_source_grid_modifiers(document, source);
  if (modifiers.empty()) return;
  const auto source_inverse = inverse(source_world);
  if (!source_inverse) return;
  for (const auto* modifier : modifiers) {
    if (!modifier->enabled || modifier->visibility == Visibility::off ||
        !deformer_targets_geometry(modifier->targets)) continue;
    const auto world = document.world_matrix(modifier->id);
    const auto inv = world ? inverse(*world) : std::nullopt;
    if (!inv || !valid_deformer_intent(*modifier)) {
      output.warning = "Grid Snap parameters or transform are invalid"; continue;
    }
    const auto to_grid = compose(*inv, source_world);
    const auto from_grid = compose(*source_inverse, *world);
    const auto sampler = prepare_field_stack_sampler(eval, document, *inv, modifier->field_assignments);
    if (!modifier->field_assignments.empty() && !sampler) {
      output.warning = "Grid Snap Field stack could not be prepared"; continue;
    }
    GridSnapPositions positions;
    if (modifier->grid_snap_fuse) positions.reserve(output.points.size());
    std::size_t written = 0;
    for (std::size_t index = 0; index < output.points.size(); ++index) {
      auto& point = output.points[index];
      const auto local = transform_point(to_grid, point.position);
      const auto snapped = grid_snap_point(local, *modifier);
      const auto ordinal = static_cast<std::uint32_t>(index);
      const auto count = static_cast<std::uint32_t>(output.points.size());
      const double influence = sampler.evaluate(1.0, local, ordinal,
          {nullptr, 0, &source, {}, ordinal}, {ordinal, count}, kModifierFieldInfluence).weighted();
      const Point mapped{std::lerp(local.x, snapped.x, influence),
                         std::lerp(local.y, snapped.y, influence)};
      const bool finite = is_finite(mapped.x) && is_finite(mapped.y);
      if (finite) {
        // First stable source ID and all its attributes win; source intent is untouched.
        if (modifier->grid_snap_fuse && !positions.try_emplace(mapped, written).second) continue;
        point.position = transform_point(from_grid, mapped);
      } else output.warning = "Grid Snap produced a non-finite point; source point retained";
      if (written != index) output.points[written] = std::move(point);
      ++written;
    }
    output.points.resize(written);
  }
  output.bounds.reset();
  for (const auto& point : output.points) {
    const Rect bounds{point.position.x - .5, point.position.y - .5, 1, 1};
    output.bounds = output.bounds ? united(*output.bounds, bounds) : bounds;
  }
}
}  // namespace vecto::core
