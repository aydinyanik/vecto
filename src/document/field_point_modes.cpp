#include "vecto/core/field_point_modes.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

constexpr std::string_view kWholeInput =
    "Read once at the center of the whole input, so everything changes together as it moves through the Field.";
constexpr std::string_view kWhereActs =
    "Read where each value acts (each corner, point or pair), so the result varies across the Field.";

// Generate modifiers that read their Fields where each value acts (GenerateFieldSampling).
bool samples_where_acting(GenerateModifierKind kind) noexcept {
  using enum GenerateModifierKind;
  return kind == rounding || kind == path_offset || kind == extrude || kind == weld || kind == bridge ||
      kind == close_gaps || kind == grid_split || kind == path_outline || kind == flow_trails;
}

// A Generate modifier that reads its Fields where each value acts.
FieldPointModes acting_point_modes(GenerateModifierKind kind) {
  const bool detail = kind == GenerateModifierKind::path_offset || kind == GenerateModifierKind::extrude;
  return FieldPointModes{false, detail, "Per Point: read where each value acts.", kWholeInput, kWhereActs};
}

}  // namespace

std::optional<FieldPointModes> field_point_modes(const Document& document, const Uuid& owner) {
  // A graph Primitive node reads like the scene primitive its settings describe (MAT-012b), a
  // Bend or deformer Modifier node like a scene deformer and a Generate node like its scene
  // Generate modifier (MAT-012).
  const auto* node = document.find_primitive(owner) ? nullptr : graph_field_node(document, owner);
  if (const auto kind = node ? graph_generate_field_kind(*node) : std::nullopt)
    return samples_where_acting(*kind) ? std::optional{acting_point_modes(*kind)} : std::nullopt;
  const bool deformer_node = node && node->kind != PropertyGraphNodeKind::primitive;
  if (node && !deformer_node)
    return FieldPointModes{false, true,
        "Like a Primitive object: Per Point for phases, Pattern Grid gaps and Line Grid variation; Whole Object "
        "for everything else.",
        "Read once at the node's origin in its object, so the whole shape changes together.",
        "Read at each element: each corner and curve point, Pattern Grid cell or Line Grid line, so the shape "
        "varies across the Field."};
  if (const auto* primitive = document.find_primitive(owner); primitive && primitive->kind != PrimitiveKind::qr_code &&
      primitive->kind != PrimitiveKind::barcode)
    return FieldPointModes{false, true,
        "Per Point for phases, Pattern Grid gaps and Line Grid variation; Whole Object for everything else.",
        "Read once at the shape's origin, so the whole shape changes together as it moves through the Field.",
        "Read at each corner and curve point, so the shape varies across the Field. Pattern Grid cells and Line "
        "Grid lines read at their centers; curves gain points where the Field varies."};
  if (deformer_node || document.find_bend(owner))
    return FieldPointModes{false, false, "Per Point: each point reads the Field where it lies.", kWholeInput,
        "Read at each point, so the deformation varies across the Field."};
  const auto* generate = document.find_generate_modifier(owner);
  if (!generate) return std::nullopt;
  if (generate->kind == GenerateModifierKind::transform)
    return FieldPointModes{true, true, "Whole Object: read once at the pivot, so the input moves as one piece.",
        "Read once at the pivot, so the input moves as one piece.",
         "Read at each path point, which bends the paths. Images, rasters and shared instances stay rigid and read at their centers."};
  if (generate->kind == GenerateModifierKind::overlap_trim)
    return FieldPointModes{true, false, "Per Object: read at each untrimmed letter or member center.", kWholeInput,
        "Letters and members read at their centers; Gap stays constant along each outline."};
  if (!samples_where_acting(generate->kind)) return std::nullopt;
  return acting_point_modes(generate->kind);
}

FieldPointSampling field_layer_point_sampling(const Document& document, const Uuid& owner, const FieldAssignment& layer) {
  if (layer.point_sampling != FieldPointSampling::automatic) return layer.point_sampling;
  if (const auto* node = document.find_primitive(owner) ? nullptr : graph_field_node(document, owner)) {
    if (node->kind != PropertyGraphNodeKind::primitive) return FieldPointSampling::per_point;
    const auto primitive = graph_primitive_intent(*node);
    return primitive && primitive_layer_defaults_per_point(*primitive, layer) ? FieldPointSampling::per_point
                                                                               : FieldPointSampling::whole_object;
  }
  if (const auto* primitive = document.find_primitive(owner))
    return primitive_layer_defaults_per_point(*primitive, layer) ? FieldPointSampling::per_point
                                                                 : FieldPointSampling::whole_object;
  const auto* generate = document.find_generate_modifier(owner);
  if (generate && generate->kind == GenerateModifierKind::overlap_trim) return FieldPointSampling::per_object;
  return generate && generate->kind == GenerateModifierKind::transform ? FieldPointSampling::whole_object
                                                                        : FieldPointSampling::per_point;
}

}  // namespace vecto::core
