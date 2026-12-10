#include "sampled_appearance_invalidation.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"

#include "transition_group_evaluation.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <algorithm>
#include <span>

namespace vecto::core {
namespace {

// A Sampler's place in hierarchy order: its artboard and its ancestors, root first, ending with it.
struct SamplerPath {
  Uuid id;
  const ArtboardIntent* board{};
  std::vector<Uuid> path;
};

// Whether `first` is listed before `second`; also when neither is listed.
bool earlier(std::span<const Uuid> children, const Uuid& first, const Uuid& second) {
  for (const auto& child : children) {
    if (child == first) return true;
    if (child == second) return false;
  }
  return true;
}

// Whether `node` is in the artwork the Sampler reads, or cannot be placed.
bool reads(const Document& document, const SamplerPath& sampler, const Uuid& node) {
  if (document.find_artboard(node)) return true;
  const auto* board = document.owning_artboard(node);
  if (!board) return true;
  if (board != sampler.board) return false;
  Uuid branch;  // the node's ancestor-or-self just below where it meets the Sampler's path
  for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor)) {
    const auto at = std::ranges::find(sampler.path, *cursor);
    if (at == sampler.path.end()) {
      branch = *cursor;
      continue;
    }
    if (at + 1 == sampler.path.end()) return false;  // the Sampler or inside it
    if (*cursor == node) return true;                 // one of its ancestors
    const auto* children = document.children_of(*cursor);
    return !children || earlier(*children, branch, *(at + 1));
  }
  return earlier(board->children, branch, sampler.path.front());
}

}  // namespace

bool appearance_reads_other_nodes(const Document& document) {
  const auto sdf_source = [](const AppearanceEntry& entry) {
    return (entry.material.type == FillMaterialType::sdf_gradient && entry.material.sdf_source.has_value()) ||
        (entry.material.type == FillMaterialType::curvature &&
         (entry.material.curvature_source.has_value() || !entry.material.curvature_occluders.empty())) ||
        (entry.material.type == FillMaterialType::thickness && entry.material.thickness_source.has_value()) ||
        (entry.material.type == FillMaterialType::pattern && entry.material.pattern_source.has_value());
  };
  const auto effect_source = [](const EffectEntry& effect) {
    return effect.enabled && (!effect.fields.empty() ||
        effect.type == EffectType::mask ||
        (effect.type == EffectType::delta_keyer && (effect.keyer_clean_plate || effect.keyer_solid_source || effect.keyer_garbage_source)) ||
        (effect.type == EffectType::fx_reference && effect.fx_reference_source) ||
        (uses_texture_source(effect.type) && effect.texture_source) ||
        (effect.type == EffectType::st_map && effect.st_map_source) ||
        // Focus Blur's Auto depth source also reads another node.
        effect.type == EffectType::focus_blur ||
        (effect.type == EffectType::surface_map && (effect.surface_source || effect.surface_reflection_source)) ||
        (effect.type == EffectType::light_wrap && (effect.light_wrap_source || effect.light_wrap_point)) ||
        (effect.type == EffectType::tone && (effect.tone_matte_source || effect.tone_light_point)) ||
        (effect.type == EffectType::refine_matte && (effect.refine_matte_keep || effect.refine_matte_remove)) ||
        (effect.type == EffectType::vignette && effect.vignette_source) ||
         (effect.type == EffectType::speed_lines && (effect.speed_lines_center || effect.speed_lines_path)) ||
        (effect.type == EffectType::halftone && !effect.halftone_shapes.empty()) ||
        (effect.type == EffectType::lens_flare && (effect.lens_flare_light || effect.lens_flare_dirt_image ||
                                                   !effect.lens_flare_occluders.empty() ||
                                                   std::ranges::any_of(effect.lens_flare.elements, [](const auto& element) {
                                                     return element.image.has_value();
                                                   }))) ||
        (effect.type == EffectType::slice && effect.slice_source.has_value()) ||
        (effect.type == EffectType::coordinate_space && effect.coordinate_space_source.has_value()) ||
        (effect.type == EffectType::path_blur && effect.path_blur_source.has_value()) ||
        (effect.type == EffectType::transition &&
         (effect.transition_shape_source || effect.transition_luma_source)));
  };
  // Mask objects read their sources' coverage.
  return !document.masks.all().empty() ||
      std::ranges::any_of(document.appearance.appearances(), [&](const ObjectAppearanceIntent& appearance) {
           return std::ranges::any_of(appearance.base_entries, sdf_source);
         }) ||
      std::ranges::any_of(document.appearance.style_definitions(), [&](const StyleDefinitionIntent& definition) {
        return std::ranges::any_of(definition.entries, sdf_source) ||
            std::ranges::any_of(definition.effects, effect_source);
      }) ||
      std::ranges::any_of(document.groups(), [&](const auto& group) {
        return group.filter_layer.has_value() || group_has_composite_effects(document, group.id);
      }) ||
      // Object graphs: Object Image of another object, and Rasterize fills that read one.
      (document.has_node_graphs() && std::ranges::any_of(graph_objects(document), [&](const Uuid& id) {
        const auto* object = document.object_of(id);
        return object && std::ranges::any_of(object->node_graphs, [&](const NodeGraphTag& graph) {
          return std::ranges::any_of(graph_effects(graph), [&](const EffectEntry& effect) {
            return effect.enabled && ((effect.type == EffectType::object_image && effect.object_image_source) ||
                                      std::ranges::any_of(effect.rasterize_appearance, sdf_source));
          });
        });
      }));
}

void add_reached_samplers(const Document& document, const DependencyIndex& index, NodeSet& changed) {
  std::vector<SamplerPath> unreached;
  for (const auto& effector : document.effectors()) {
    if (effector.kind != EffectorKind::sampler || changed.contains(effector.id)) continue;
    SamplerPath sampler{effector.id, document.owning_artboard(effector.id), {}};
    for (std::optional<Uuid> cursor{effector.id}; cursor; cursor = document.parent_of(*cursor))
      sampler.path.push_back(*cursor);
    std::ranges::reverse(sampler.path);
    unreached.push_back(std::move(sampler));
  }
  if (unreached.empty() || changed.empty()) return;
  NodeSet reached = changed;
  index.propagate(document, reached, [](const Uuid&) {});
  // Each round checks only the nodes the previous round's Samplers reached.
  for (std::size_t checked{}; checked < reached.size();) {
    const auto first = checked;
    checked = reached.size();
    const auto hit = std::ranges::partition(unreached, [&](const SamplerPath& sampler) {
      if (!sampler.board) return false;
      for (auto node = first; node < checked; ++node)
        if (reads(document, sampler, reached[node])) return false;
      return true;
    });
    if (hit.empty()) break;
    for (const auto& sampler : hit) {
      changed.insert(sampler.id);
      reached.insert(sampler.id);
    }
    unreached.erase(hit.begin(), hit.end());
    index.propagate(document, reached, [](const Uuid&) {});
  }
}

}  // namespace vecto::core
