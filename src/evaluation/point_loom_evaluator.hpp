#pragma once

#include "vecto/core/point_identity.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "effector_field_evaluator.hpp"
#include "deformer_field_evaluation.hpp"
#include "point_loom_object_connections.hpp"
#include "point_loom_strand.hpp"

#include <algorithm>
#include <map>

namespace vecto::core {

struct LoomKnot final {
  Point position{}; // Loom-local, after source evaluation.
  double scale{1.0};
  std::optional<Color> color{};
  double opacity{1.0};
};

// Kinds whose semantic controls are outline corners rounded by Corner Radius.
inline bool primitive_rounds_controls(const PrimitiveIntent& primitive) noexcept {
  switch (primitive.kind) {
    case PrimitiveKind::star:
      return primitive.corner_radius > 0 || primitive.inner_corner_radius > 0;
    case PrimitiveKind::rectangle: case PrimitiveKind::polygon: case PrimitiveKind::arrow: case PrimitiveKind::capsule:
    case PrimitiveKind::cross: case PrimitiveKind::gear: case PrimitiveKind::trapezoid:
    case PrimitiveKind::parallelogram: case PrimitiveKind::speech_bubble:
    case PrimitiveKind::heart: case PrimitiveKind::teardrop:
      return primitive.corner_radius > 0;
    default: return false;
  }
}

// A rounded corner's knot is the fillet point nearest its sharp source control,
// read from the evaluated outline. Sharp controls project onto themselves.
inline void round_loom_controls(std::vector<SemanticPoint>& controls, const CanonicalPath& outline,
                                EvaluationQuality quality) {
  loom_detail::CurveTree curves;
  loom_detail::add_path_curves(curves, outline, quality);
  if (curves.nodes.empty()) return;
  curves.finish();
  const double tolerance = quality == EvaluationQuality::final ? .001 : .02;
  for (auto& control : controls) {
    loom_detail::CurveTree point;
    const auto p = control.position;
    point.add({p, p, p, p}, true);
    point.finish();
    std::size_t work_left = 20000;
    if (const auto closest = loom_detail::closest(curves, point, tolerance, work_left))
      control.position = closest->first;
  }
}

inline std::vector<DrawItem> evaluate_point_loom(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& loom,
    const ArtboardIntent& artboard, const Uuid& owner,
    AffineTransform loom_world, std::span<const DrawItem> inputs,
    const PointSourceResolver& points, EvaluationQuality quality,
    std::optional<EvaluationWarning>& warning, bool visible) {
  const auto loom_inverse = inverse(loom_world);
  if (!loom_inverse) {
    warning = EvaluationWarning{loom.id, "Point Loom transform cannot be inverted", false};
    return {};
  }
  std::map<std::uint32_t, std::vector<LoomKnot>> strands;
  std::size_t knot_count{};
  bool overflow{};
  const auto append = [&](std::uint32_t id, LoomKnot knot) {
    if (++knot_count > 100000) { overflow = true; return; }
    strands[id].push_back(std::move(knot));
  };
  const auto collect = [&](auto&& self, const Uuid& source) -> void {
    if (overflow) return;
    const auto* generator = document.find_generate_modifier(source);
    if (generator && !generator->enabled) {
      for (const auto& child : generator->children) self(self, child);
      return;
    }
    if (!document.enabled_of(source).value_or(false)) return;
    const auto world = document.world_matrix(source);
    if (!world) return;
    if (document.point_source(source)) {
      const auto evaluated = points ? points(source) : nullptr;
      if (!evaluated) return;
      if (evaluated->warning) warning = EvaluationWarning{loom.id, *evaluated->warning, false};
      const auto source_to_loom = compose(*loom_inverse, *world);
      for (const auto& point : evaluated->points) {
        if (!point.point_id) continue;
        // Point-source colors are multipliers; neutral white carries no strand
        // color. Keep Loom's authored stroke in that case, rather than replacing
        // it with an invisible white-on-white stroke for ordinary painted points.
        const auto color = color_in_space(point.color, ColorSpace::srgb) == Color{255,255,255,255}
            ? std::optional<Color>{} : std::optional<Color>{point.color};
        append(*point.point_id, {transform_point(source_to_loom, point.position),
            std::sqrt(std::abs(point.scale.x * point.scale.y)), color, point.opacity});
      }
      return;
    }
    std::vector<SemanticPoint> controls;
    if (const auto* path = document.find_path(source)) {
      for (const auto& contour : path->contours)
        for (const auto& anchor : contour.anchors)
          if (anchor.point_id) controls.push_back({*anchor.point_id, anchor.position});
    } else if (const auto* primitive = document.find_primitive(source)) {
      controls = primitive_semantic_points(*primitive);
      if (primitive_rounds_controls(*primitive))
        round_loom_controls(controls, make_primitive_path(*primitive), quality);
    }
    if (!controls.empty()) {
      const auto input = std::ranges::find_if(inputs, [&](const DrawItem& item) {
        return !item.generated_instance && (item.source.text().empty() ? item.owner : item.source) == source;
      });
      // A one-anchor editable Curve still publishes its authored control even
      // though it has no drawable segment yet.
      if (input == inputs.end() && !(document.find_path(source) && controls.size() == 1)) return;
      struct Mapping {
        const BendIntent* bend;
        ModifierMapping mapping;
        AffineTransform inverse;
        BendEvaluationContext context;
      };
      std::vector<Mapping> mappings;
      if (input != inputs.end()) for (const auto& mapping : input->modifier_mappings) {
        if (mapping.modifier == loom.id) continue;
        if (const auto* generated = document.find_generate_modifier(mapping.modifier);
            generated && generated->enabled) return;
        const auto* bend = document.find_bend(mapping.modifier);
        if (!bend || !bend->enabled || !deformer_targets_geometry(bend->targets)) continue;
        const auto host_inverse = inverse(mapping.host_world);
        if (!host_inverse) return;
        const auto& fields = bend->field_assignments;
        const auto sampler = prepare_field_stack_sampler(eval, document, *host_inverse, fields);
        if (!fields.empty() && !sampler) continue; // Matches modifier passthrough.
        BendEvaluationContext context{quality, mapping.host_world, mapping.host_world};
        const auto reference = [&](const std::optional<Uuid>& id) -> std::shared_ptr<const CanonicalPath> {
          const auto* path = id ? document.find_path(*id) : nullptr;
          const auto transform = path ? document.world_matrix(*id) : std::nullopt;
          if (!path || !transform) return {};
          return transform_canonical_path(std::make_shared<const CanonicalPath>(make_editable_path(*path)),
                                          compose(*host_inverse, *transform));
        };
        context.spline_path = reference(bend->spline); context.rail_path = reference(bend->rail);
        if (!fields.empty()) {
          const auto member = field_sample_index(*input, input - inputs.begin(), inputs.size());
          bind_deformer_fields(context, *bend, sampler, member, input->instance_selections,
                               deformer_input_center({&*input, 1}, *host_inverse));
        }
        mappings.push_back({bend, mapping, *host_inverse, std::move(context)});
      }
      for (auto& point : controls) {
        auto position = transform_point(*world, point.position);
        bool stable = true;
        for (const auto& prepared : mappings) {
          const auto mapped = map_deformer_point(transform_point(prepared.inverse, position),
              *prepared.bend, prepared.mapping.scope_bounds, prepared.context);
          if (!mapped.point) { stable = false; break; }
          position = transform_point(prepared.mapping.host_world, *mapped.point);
        }
        if (stable) append(point.point_id, {transform_point(*loom_inverse, position)});
      }
      return;
    }
    // A procedural result is not its hidden source topology.
    if (document.find_generate_modifier(source)) return;
    if (const auto* children = document.children_of(source))
      for (const auto& child : *children) self(self, child);
  };
  if (loom.loom_connection == LoomConnection::point_ids) {
    for (const auto& child : loom.children) collect(collect, child);
  } else {
    const auto connections = loom_object_connections(document, loom, inputs, quality, warning);
    for (std::size_t i = 0; i < connections.size(); ++i)
      for (auto point : connections[i]) append(static_cast<std::uint32_t>(i), {transform_point(*loom_inverse, point)});
  }
  if (overflow) {
    warning = EvaluationWarning{loom.id, "Point Loom exceeded the 100000 control-point budget", false};
    return {};
  }
  std::vector<DrawItem> result;
  for (const auto& [id, knots] : strands) {
    if (knots.size() < 2) continue;
    std::vector<Point> positions;
    positions.reserve(knots.size());
    for (const auto& knot : knots) positions.push_back(knot.position);
    std::vector<double> distances;
    const bool closed = loom.loom_closed && loom.loom_connection == LoomConnection::pivots;
    auto path = loom_strand_path(positions, loom.loom_spline, closed, quality, distances);
    // The last knot's element; a closed strand continues with its closing segment.
    const auto last_knot = knots.size() - 1;
    if (loom.selection_outputs.first_and_last) {
      path.selections.push_back({{loom.id, "generated/first_and_last"}, 0, 1});
      path.selections.push_back({{loom.id, "generated/first_and_last"}, last_knot, last_knot + 1});
    }
    if (loom.selection_outputs.all_points) select_path(path, loom.id, "generated/all_points");
    DrawItem item{owner, std::make_shared<const CanonicalPath>(std::move(path)), {},
                  decompose(loom_world).value_or(TransformIntent{}), {}, artboard.id};
    item.source = loom.id;
    item.loom_strand = id;
    item.world_matrix = loom_world;
    item.local_bounds = item.path->bounds;
    item.paint_visible = visible;
    apply_appearance_program(document, loom.id, item, &warning);
    std::erase_if(item.appearance_program.edit(), [](const auto& entry) {
      return entry.kind != AppearanceEntryKind::stroke;
    });
    const auto apply_point_appearance = [&](auto& entry) {
      if (knots.front().color) {
        entry.color = *knots.front().color;
        entry.material = FillMaterialIntent{};
      }
      entry.opacity *= knots.front().opacity;
      entry.stroke_width_profile.clear();
      for (std::size_t i = 0; i < knots.size(); ++i) {
        const double t = distances.back() > 0 ? distances[i] / distances.back() :
            static_cast<double>(i) / (knots.size() - 1);
        entry.stroke_width_profile.push_back({Uuid{loom.id.text() + "/" + std::to_string(id) + "/" + std::to_string(i)},
                                              t, knots[i].scale, knots[i].scale});
      }
      // A closed strand returns to the first knot's width at the end of the loop.
      if (distances.size() > knots.size())
        entry.stroke_width_profile.push_back({Uuid{loom.id.text() + "/" + std::to_string(id) + "/close"},
                                              1.0, knots.front().scale, knots.front().scale});
    };
    for (auto& entry : item.appearance_program) apply_point_appearance(entry);
    for (auto& style : item.style_program) {
      std::erase_if(style.entries.edit(), [](const auto& entry) {
        return entry.kind != AppearanceEntryKind::stroke;
      });
      for (auto& entry : style.entries) apply_point_appearance(entry);
    }
    item.transformed_bounds = transformed_bounds(item.local_bounds, loom_world);
    item.visual_bounds = padded(item.transformed_bounds, 1.0);
    update_appearance_visual_bounds(item);
    result.push_back(std::move(item));
  }
  return result;
}

}  // namespace vecto::core
