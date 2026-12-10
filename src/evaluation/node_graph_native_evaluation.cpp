#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/geometry/generate.hpp"
#include "vecto/geometry/path_reverse.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "node_graph_bend.hpp"
#include "node_graph_blend.hpp"
#include "node_graph_bounds.hpp"
#include "node_graph_set_appearance.hpp"
#include "node_graph_cloner.hpp"
#include "node_graph_generate_fields.hpp"
#include "graph_modeling_geometry.hpp"
#include "graph_attribute_transfer.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
bool finite_matrix(AffineTransform m) {
  return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) &&
      std::isfinite(m.d) && std::isfinite(m.tx) && std::isfinite(m.ty);
}

// The owner-local curves of `input`'s members, in member order.
std::vector<CanonicalPath> owner_local_paths(const GraphGeometry& input) {
  std::vector<CanonicalPath> paths;
  paths.reserve(input.members.size());
  for (const auto& member : input.members) paths.push_back(*transform_canonical_path(member.path, member.local_matrix));
  return paths;
}

// Member `index`'s curve alone. With Index, Time or Sound Fields it reads its own member's
// Fields, as the scene modifier evaluates each input curve (GenerateFieldSampling::per_curve).
geometry::GenerateResult evaluate_generate_member(GraphGenerateFields& fielded, std::size_t index,
    const CanonicalPath& path, std::size_t budget, const geometry::GenerateEvaluationContext& context) {
  const std::vector<CanonicalPath> single{path};
  auto* sampling = fielded.sampling();
  if (!sampling || !sampling->per_curve()) return geometry::evaluate_generate(single, fielded.intent(), budget, context);
  const auto intent = sampling->scope(index, single);
  auto result = geometry::evaluate_generate(single, intent, budget, context);
  sampling->unscope();
  return result;
}
}  // namespace

namespace {
std::optional<GraphValue> evaluate_native(const PropertyGraphNode& node,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context, GraphDeformerFields* fields) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  if (!graph_native_type(node) || inputs.size() != graph_input_count(node)) return fail("Native geometry settings are invalid.");
  const auto count = graph_geometry_input_count(node);
  std::vector<GraphGeometryPtr> geometry;
  std::size_t members{};
  for (std::size_t port = 0; port < count; ++port) {
    const auto* value = std::get_if<GraphGeometryPtr>(&inputs[port]);
    if (!value || !*value) return fail("Connect Geometry to each geometry input.");
    if ((*value)->members.size() > kMaximumClonerCount - members) return fail("Geometry exceeds the native member budget.");
    members += (*value)->members.size();
    for (const auto& member : (*value)->members)
      if (!member.path || !finite_matrix(member.local_matrix)) return fail("Input geometry has an invalid path or transform.");
    geometry.push_back(*value);
  }
  std::vector<AnimationValue> values;
  for (std::size_t port = graph_native_input_count(node); port < inputs.size(); ++port) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[port]);
  auto configured = configured_graph_native_source(node, values);
  if (!configured) return fail("Native geometry settings have an incompatible type or value.");
  auto& source = *configured; auto& document = source.document;
  if (node.kind == K::bounds) {
    auto bounds = evaluate_graph_bounds(*source.type, values, *geometry.front(), error);
    const auto* box = bounds ? std::get_if<GraphGeometryPtr>(&*bounds) : nullptr;
    // The box is one new shape around every input shape: it takes the first look found.
    const auto* look = first_graph_member_look(geometry);
    if (!box || !*box || !look) return bounds;
    auto kept = std::make_shared<GraphGeometry>(**box);
    for (auto& member : kept->members) carry_graph_member_look(*look, member);
    return GraphValue{GraphGeometryPtr{std::move(kept)}};
  }
  if (node.kind == K::set_appearance)
    return evaluate_graph_set_appearance(node, *source.type, values, geometry.front(), inputs, error);
  if (node.kind == K::bend) return evaluate_graph_bend(*document.find_bend(source.owner), geometry.front(), context, error, fields);
  if (node.kind == K::cloner || node.kind == K::automata) return evaluate_graph_cloner(document, *document.find_generate_modifier(source.owner), *geometry.front(), node.id, error);
  if (node.kind == K::blend_geometry) return evaluate_graph_blend(*document.find_blend(source.owner), node.shape_profile, *geometry[0], *geometry[1], error);
  auto result = std::make_shared<GraphGeometry>();
  const auto output = [&] { return GraphValue{GraphGeometryPtr{result}}; };
  // A Generate node's wired Fields sample as on its scene modifier (GraphGenerateFields).
  std::string field_error;
  if (node.kind == K::symmetry) {
    auto intent = *document.find_generate_modifier(source.owner); intent.id = node.id;
    std::size_t remaining = 100'000;
    const auto paths = owner_local_paths(*geometry.front());
    GraphGenerateFields fielded(intent, paths, *geometry.front(), fields);
    geometry::GenerateEvaluationContext fielded_context;
    if (!fielded.bind(fielded_context, field_error)) return fail(std::move(field_error));
    // Symmetry is contour-local: mirror each source member in owner-local space,
    // retaining its fill/population boundaries and the native copy order within it.
    // All members share one native output budget.
    for (std::size_t i = 0; i < geometry.front()->members.size(); ++i) {
      const auto& member = geometry.front()->members[i];
      if (member.path->elements.empty()) continue;
      const auto& path = paths[i];
      auto generated = evaluate_generate_member(fielded, i, path, remaining, fielded_context);
      if (generated.overflow) return fail("Symmetry exceeded the native work/output budget.");
      if (generated.warning) return fail("Symmetry: " + *generated.warning);
      if (generated.paths.empty() && !generated.valid_empty)
        return fail("Symmetry has no usable contours; native source bypass is active.");
      for (auto& part : generated.paths) {
        const auto segments = std::ranges::count_if(part.path.elements, [](const auto& element) {
          return element.verb != PathVerb::move && element.verb != PathVerb::close;
        });
        if (std::size_t(segments) > remaining) return fail("Symmetry exceeded the native work/output budget.");
        remaining -= segments;
        if (!segments) continue; // A sector can legitimately clip away the source.
        part.path.fill_rule = path.fill_rule;
        result->members.push_back({std::make_shared<const CanonicalPath>(std::move(part.path)), {},
            member.index, member.count, member.filled_region});
        carry_graph_member_look(member, result->members.back());
      }
    }
    return output();
  }
  if (node.kind == K::reverse_curve) {
    std::size_t remaining = 100'000;
    for (const auto& member : geometry.front()->members) {
      const auto segments = std::ranges::count_if(member.path->elements,
          [](const auto& element) { return element.verb != PathVerb::move; });
      if (std::size_t(segments) > remaining) return fail("Reverse Curve exceeded the native segment budget.");
      remaining -= segments;
    }
    // Reversal is contour-local and commutes with member transforms. Keep the
    // existing local frame and separate population/fill semantics without baking.
    result->members = geometry.front()->members;
    for (auto& member : result->members) {
      graph_reverse_member_metadata(member);
      member.path = std::make_shared<const CanonicalPath>(geometry::reverse_path(*member.path));
    }
    return output();
  }
  if (node.kind == K::subdivide) {
    auto intent = *document.find_generate_modifier(source.owner); intent.id = node.id;
    std::size_t remaining = 100'000;
    const auto paths = owner_local_paths(*geometry.front());
    GraphGenerateFields fielded(intent, paths, *geometry.front(), fields);
    geometry::GenerateEvaluationContext fielded_context;
    if (!fielded.bind(fielded_context, field_error)) return fail(std::move(field_error));
    // Subdivision is contour-local. Keep separate paint objects/populations and
    // their fill rules while sharing the native output budget across members.
    for (std::size_t i = 0; i < geometry.front()->members.size(); ++i) {
      const auto& member = geometry.front()->members[i];
      const auto* path = &paths[i];
      std::size_t segments{}; Point start{}, cursor{};
      for (const auto& element : path->elements) {
        if (element.verb == PathVerb::move) start = cursor = element.points[0];
        else if (element.verb == PathVerb::close) {
          if (std::hypot(cursor.x - start.x, cursor.y - start.y) > 1.e-8) ++segments;
          cursor = start;
        } else {
          ++segments;
          cursor = element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
        }
      }
      if (segments > remaining / intent.subdivisions) return fail("Subdivide exceeded the native segment budget.");
      auto generated = evaluate_generate_member(fielded, i, *path, remaining, fielded_context);
      if (generated.overflow) return fail("Subdivide exceeded the native segment budget.");
      if (generated.warning || (generated.paths.empty() && !generated.valid_empty && !path->elements.empty()))
        return fail("Subdivide has no usable contours; native source bypass is active.");
      remaining -= segments * intent.subdivisions;
      for (auto& part : generated.paths) {
        part.path.fill_rule = path->fill_rule;
        result->members.push_back({std::make_shared<const CanonicalPath>(std::move(part.path)), {}, member.index, member.count, member.filled_region});
        carry_graph_member_look(member, result->members.back());
      }
    }
    return output();
  }
  if (node.kind == K::path_offset || node.kind == K::trim_curve || node.kind == K::rounding || node.kind == K::resampler || node.kind == K::weld || node.kind == K::bridge || node.kind == K::close_gaps) {
    if (geometry.front()->members.empty()) return output();
    std::vector<CanonicalPath> paths;
    paths.reserve(members);
    for (const auto& member : geometry.front()->members)
      paths.push_back(*transform_canonical_path(member.path, member.local_matrix));
    // Distances apply after member-local transforms, with one native work/output
    // budget. Weld clusters across ALL members; provenance preserves each source's
    // fill/population boundaries without restricting its collective candidate set.
    auto intent = *document.find_generate_modifier(source.owner);
    intent.id = node.id;
    if (node.kind == K::trim_curve) {
      for (std::size_t i = 0; i < 3; ++i)
        if (!valid_trim_profile(node.trim_profiles[i], i ? 1. : kMaximumTrimsPerIteration)) return fail("Trim Curve profile is invalid.");
      intent.trim.count_profile = node.trim_profiles[0]; intent.trim.length_profile = node.trim_profiles[1]; intent.trim.speed_profile = node.trim_profiles[2];
    }
    GraphGenerateFields fielded(intent, paths, *geometry.front(), fields);
    geometry::GenerateEvaluationContext generate_context; generate_context.time_seconds = time_seconds;
    generate_context.preserve_weld_sources = node.kind == K::weld;
    generate_context.preserve_join_sources = node.kind == K::bridge || node.kind == K::close_gaps;
    if (!fielded.bind(generate_context, field_error)) return fail(std::move(field_error));
    auto* sampling = fielded.sampling();
    auto generated = sampling && sampling->per_curve() ? sampling->evaluate_per_curve({}, 100'000)
                                                       : geometry::evaluate_generate(paths, fielded.intent(), 100'000, generate_context);
    const auto label = graph_native_type(node)->label;
    if (generated.overflow) return fail(label + " exceeded the native work/output budget.");
    if (generated.warning) return fail(label + ": " + *generated.warning);
    if (generated.paths.empty() && !generated.valid_empty)
      return fail(label + " has no usable contours; native source bypass is active.");
    result->members.reserve(generated.paths.size());
    for (auto& path : generated.paths) {
      if (!path.source_index || *path.source_index >= members) return fail(label + " lost native source provenance.");
      const auto& member = geometry.front()->members[*path.source_index];
      bool filled = member.filled_region && (node.kind != K::trim_curve ||
          std::ranges::count(path.path.elements, PathVerb::move, &PathElement::verb) ==
           std::ranges::count(path.path.elements, PathVerb::close, &PathElement::verb));
      // Bridge aggregates contributors in native order: retain the leading
      // member's fill rule/population, but never promote a joined centerline.
      if (generate_context.preserve_join_sources) for (const auto source_index : path.source_indices) {
        if (source_index >= members) return fail(label + " lost native contributor provenance.");
        filled = filled && geometry.front()->members[source_index].filled_region;
      }
      result->members.push_back({std::make_shared<const CanonicalPath>(std::move(path.path)), {},
          member.index, member.count, filled});
      // A joined piece keeps the look of its leading contributor.
      carry_graph_member_look(member, result->members.back());
    }
    return output();
  }
  if (node.kind == K::expand_stroke) {
    if (!robust_boolean_backend_available()) return fail("Expand Stroke requires the native stroke geometry backend.");
    const auto property = stroke_animation_property(source.stroke, "stroke_width");
    auto field = std::string_view(property);
    const auto& stroke = *stroke_animation_target(document, source.owner, field);
    if (stroke.stroke_width == 0) return output();
    result->members.reserve(members);
    for (const auto& member : geometry.front()->members) {
      if (member.path->elements.empty()) continue;
      const auto centerline = transform_canonical_path(member.path, member.local_matrix);
      auto outline = expand_canonical_stroke(*centerline, stroke.stroke_width,
          stroke.stroke_cap, stroke.stroke_join, stroke.miter_limit);
      if (outline.elements.empty()) continue;
      result->members.push_back({
          std::make_shared<const CanonicalPath>(std::move(outline)), {}, member.index, member.count, true});
      // The outline keeps the line's look as it is: its fill look fills it, its stroke look
      // strokes it, as with the owner's look.
      carry_graph_member_look(member, result->members.back());
    }
    return output();
  }
  if (node.kind == K::combine_geometry) {
    result->members.reserve(members);
    for (const auto& input : geometry) for (auto member : input->members) {
      if (!finite_matrix(member.local_matrix)) return fail("Combine Geometry received a non-finite transform.");
      result->members.push_back(std::move(member));
    }
    return output();
  }
  const auto& boolean = *document.find_boolean(source.owner);
  if (boolean.mode != BooleanMode::compound && !robust_boolean_backend_available())
    return fail("Boolean Geometry requires the robust Boolean backend.");
  const BooleanEvaluationOptions options{EvaluationQuality::preview, .25,
      boolean.compound_winding_rule == CompoundWindingRule::even_odd ? FillRule::even_odd : FillRule::non_zero};
  std::vector<std::vector<std::shared_ptr<const CanonicalPath>>> operands(count);
  for (std::size_t port = 0; port < count; ++port) for (const auto& member : geometry[port]->members) {
    if (member.path->elements.empty()) continue;
    // Native open primitive strokes do not participate in filled Booleans.
    if (!member.filled_region) {
      error = "Centerline curve is not a filled Boolean operand and was skipped."; continue;
    }
    operands[port].push_back(transform_canonical_path(member.path, member.local_matrix));
  }
  const auto combine = [&](const auto& paths, BooleanMode mode) {
    auto evaluated = evaluate_boolean_paths(paths, mode, options);
    if (evaluated.warning) error = *evaluated.warning;
    return evaluated.warning ? std::shared_ptr<const CanonicalPath>{} : evaluated.path;
  };
  std::shared_ptr<const CanonicalPath> path;
  if (boolean.mode == BooleanMode::compound) {
    operands[0].insert(operands[0].end(), operands[1].begin(), operands[1].end());
    path = combine(operands[0], boolean.mode);
  } else {
    // Each socket is one region: all A members are the minuend, never subtractors.
    const auto a = combine(operands[0], BooleanMode::union_);
    const auto b = combine(operands[1], BooleanMode::union_);
    if (!a || !b) return fail(error.empty() ? "Boolean operand evaluation failed." : error);
    const bool empty_a = a->elements.empty(), empty_b = b->elements.empty();
    // The native kernel filters empty paths. Preserve binary empty-set semantics
    // before calling it, so an empty A never promotes B to the minuend.
    if (boolean.mode == BooleanMode::difference && (empty_a || empty_b)) path = a;
    else if (boolean.mode == BooleanMode::intersection && (empty_a || empty_b)) path = std::make_shared<const CanonicalPath>();
    else path = combine(std::vector{a, b}, boolean.mode);
  }
  if (!path) return fail(error.empty() ? "Boolean Geometry evaluation failed." : error);
  if (path->elements.empty()) return output();
  result->members.push_back({std::move(path), {}});
  // One result from every operand: it takes the first look found, input A before input B.
  if (const auto* look = first_graph_member_look(geometry)) carry_graph_member_look(*look, result->members.back());
  return output();
}

}  // namespace

std::optional<GraphValue> evaluate_graph_native(const PropertyGraphNode& node,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context, GraphDeformerFields* fields) {
  if (node.kind == K::primitive) return evaluate_graph_primitive(node, inputs, error);
  if (node.kind == K::modifier) return evaluate_graph_modifier(node, inputs, error, time_seconds, context, fields);
  auto result = evaluate_native(node, inputs, error, time_seconds, context, fields);
  // Operations that keep members by index carry attributes by provenance.
  const bool carries = node.kind == K::combine_geometry ||
      node.kind == K::cloner || node.kind == K::automata || node.kind == K::reverse_curve || node.kind == K::bounds ||
      node.kind == K::set_appearance;
  if (!result || carries || graph_geometry_input_count(node.kind) != 1 || inputs.empty()) return result;
  const auto* input = std::get_if<GraphGeometryPtr>(&inputs.front());
  auto* output = std::get_if<GraphGeometryPtr>(&*result);
  if (!input || !*input || !output || !*output) return result;
  // Bend moves its members without making new shapes: they keep their looks.
  if (node.kind == K::bend && graph_geometry_has_appearance(**input)) {
    auto kept = std::make_shared<GraphGeometry>(**output);
    carry_graph_member_appearance(**input, *kept);
    result = GraphValue{GraphGeometryPtr{kept}};
    output = std::get_if<GraphGeometryPtr>(&*result);
  }
  const bool attributed = std::ranges::any_of((*input)->members, [](const auto& member) {
    return (member.attributes && !member.attributes->columns.empty()) || member.point_attributes;
  });
  if (!attributed) return result;
  auto transferred = std::make_shared<GraphGeometry>(**output);
  transfer_graph_attributes_by_index(**input, *transferred, node.kind == K::bend);
  return GraphValue{GraphGeometryPtr{std::move(transferred)}};
}
}  // namespace vecto::core
