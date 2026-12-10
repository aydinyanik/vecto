#include "vecto/core/particles_3d_frame.hpp"
#include "layer_3d_occurrences.hpp"
#include "layer_3d_evaluation.hpp"
#include "draw_item_runs.hpp"

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <type_traits>
#include <algorithm>
#include <cmath>

namespace vecto::core {
void apply_occurrence_composite_scope(const Document& document, Uuid node, DrawItemRuns& items,
    bool independent_highlight, std::optional<Rect> clip, AffineTransform node_matrix) {
  const auto* object = document.object_of(node);
  if (!object) return;
  bool clears_own_clip{};
  items.for_each([&](const DrawItem& item, Point) { clears_own_clip |= item.ignore_parent_clip == node; });
  if (clears_own_clip || object->ignore_clip != IgnoreClip::off) for (auto& item : items.edit()) {
    if (item.ignore_parent_clip == node) item.ignore_parent_clip.reset();
    if (object->ignore_clip == IgnoreClip::immediate_parent) item.ignore_parent_clip = object->parent;
    if (object->ignore_clip == IgnoreClip::all_ancestors) item.ignore_ancestor_clips = true;
  }
  if (independent_highlight) return;
  const auto* group = document.find_group(node);
  const bool linear = group && group->blend_math == GroupBlendMath::linear;
  const bool isolating = group && (object->blend_mode == BlendMode::normal || group->composition || linear);
  if (object->opacity == 1 && !isolating && !clip &&
      (object->blend_mode == BlendMode::normal || object->blend_mode == BlendMode::pass_through)) return;
  ObjectCompositeScope scope{node, object->opacity, object->blend_mode};
  // Artboard instances and Linear Blend Math isolate their contents.
  if (group && (group->composition || linear) && scope.blend_mode == BlendMode::pass_through) scope.blend_mode = BlendMode::normal;
  scope.linear_blend = linear;
  if (clip) { scope.clip = clip; scope.clip_to_world = node_matrix; }
  for (auto& item : items.edit()) item.composite_scopes.insert(item.composite_scopes.begin(), scope);
}
bool evaluated_item_spatial(const Document& document, const DrawItem& item) {
  if (item.expansion_path.empty()) return spatial_inherited(document, item.owner);
  auto source = item.source.empty() ? item.owner : item.source;
  for (auto edge = item.expansion_path.rbegin(); edge != item.expansion_path.rend(); ++edge) {
    for (auto node = std::optional{source}; node; node = document.parent_of(*node)) {
      if (*node == edge->source_root && edge->kind == OccurrenceExpansionKind::instance_reference) break;
      if (const auto* object = document.object_of(*node); object && object->transform.spatial.enabled) return true;
      if (*node == edge->source_root) break;
    }
    source = edge->owner;
  }
  return spatial_inherited(document, source);
}
void remap_occurrence_items(EvaluatedOccurrences& records, std::span<const std::optional<std::size_t>> items) {
  std::erase_if(records, [&](auto& record) {
    if (auto* paint = std::get_if<Layer3DPaintCommand>(&record); paint && paint->operation == Layer3DPaintOperation::draw_item) {
      if (paint->index >= items.size() || !items[paint->index]) return true;
      paint->index = *items[paint->index];
    } else if (auto* participant = std::get_if<EvaluatedParticipant>(&record)) {
      std::vector<std::size_t> mapped;
      for (const auto index : participant->items) if (index < items.size() && items[index]) mapped.push_back(*items[index]);
      participant->items = std::move(mapped);
    }
    return false;
  });
}
std::optional<SpatialMatrix> evaluated_item_placement(const Document& document, const DrawItem& item) {
  const auto source = item.source.empty() ? item.owner : item.source;
  auto spatial = spatial_world(document, source);
  auto flat = document.world_matrix(source);
  if (!spatial || !flat) return std::nullopt;
  for (auto edge = item.expansion_path.rbegin(); edge != item.expansion_path.rend(); ++edge) {
    const auto root_world = document.world_matrix(edge->source_root);
    const auto root_inverse = root_world ? inverse(*root_world) : std::nullopt;
    if (!root_inverse) return std::nullopt;
    if (edge->kind == OccurrenceExpansionKind::instance_reference) {
      const auto target_world = document.world_matrix(edge->owner);
      const auto root_spatial = spatial_world(document, edge->source_root);
      const auto target_spatial = spatial_world(document, edge->owner);
      const auto inverse_spatial = root_spatial ? inverse(*root_spatial) : std::nullopt;
      if (!target_world || !target_spatial || !inverse_spatial) return std::nullopt;
      *flat = compose(*target_world, compose(*root_inverse, *flat));
      *spatial = compose(*target_spatial, compose(*inverse_spatial, *spatial));
    } else {
      const auto clone = std::ranges::find_if(item.clone_occurrences, [&](const auto& value) {
        return value.cloner == edge->owner && value.source == edge->source_root && value.index == edge->index;
      });
      if (clone == item.clone_occurrences.end()) continue;
      // source_to_world is flattened through outer expansions for picking. Use
      // the slot's local placement here so each expansion applies exactly once.
      const auto generator = document.world_matrix(edge->owner);
      const auto generator_inverse = generator ? inverse(*generator) : std::nullopt;
      if (!generator || !generator_inverse) return std::nullopt;
      const auto delta = compose(*generator, compose(clone->placement, *generator_inverse));
      *flat = compose(delta, *flat);
      // The slot's placement acts in the generator's own 3D frame, so a generator turned in
      // depth (or inside a turned parent) carries its whole arrangement; a clone with depth
      // uses its 3D placement. Without 3D ancestors this equals the planar delta.
      const auto generator_spatial = spatial_world(document, edge->owner);
      const auto generator_spatial_inverse = generator_spatial ? inverse(*generator_spatial) : std::nullopt;
      if (!generator_spatial || !generator_spatial_inverse) return std::nullopt;
      const auto slot = clone->spatial_placement.value_or(spatial_matrix(clone->placement));
      *spatial = compose(*generator_spatial, compose(slot, compose(*generator_spatial_inverse, *spatial)));
    }
  }
  const auto inverse_flat = inverse(*flat);
  if (!inverse_flat) return std::nullopt;
  // A flat clone with depth: its Cloner's 3D placement replaces the planar one baked into
  // world_matrix. Clones of 3D sources were placed by their expansion edges above.
  if (item.clone_occurrences.size() == 1 && item.clone_occurrences.front().spatial_placement) {
    const auto& clone = item.clone_occurrences.front();
    const bool expanded = std::ranges::any_of(item.expansion_path, [&](const auto& edge) {
      return edge.owner == clone.cloner && edge.index == clone.index;
    });
    const auto generator = document.world_matrix(clone.cloner);
    const auto placed_inverse = generator ? inverse(compose(*generator, clone.placement)) : std::nullopt;
    if (!expanded && placed_inverse)
      return compose(*spatial, compose(spatial_matrix(compose(*inverse_flat, *generator)),
          compose(*clone.spatial_placement, spatial_matrix(compose(*placed_inverse, item.world_matrix)))));
  }
  return compose(*spatial, spatial_matrix(compose(*inverse_flat, item.world_matrix)));
}
namespace {
// True when every record survives with its indices unchanged, as when the only
// board of a scene is retained.
bool remap_keeps_occurrences(const EvaluatedOccurrences& records, const Layer3DSceneRemap& remap) {
  if (remap.output_from_source) return false;
  const auto same = [](const auto& map, std::size_t index) { return index < map.size() && map[index] == index; };
  const auto retained = [&](const Uuid& board) { return std::ranges::find(remap.retained_artboards, board) != remap.retained_artboards.end(); };
  std::size_t depth{};
  for (const auto& record : records) {
    if (const auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
      if (!retained(boundary->context.artboard) || !same(remap.paint_scopes, boundary->paint_scope)) return false;
      ++depth;
    } else if (std::holds_alternative<EvaluatedLayerEnd>(record)) {
      if (depth == 0) return false;
      --depth;
    } else if (const auto* participant = std::get_if<EvaluatedParticipant>(&record)) {
      if (!retained(participant->context.artboard) ||
          !std::ranges::all_of(participant->items, [&](std::size_t item) { return same(remap.items, item); })) return false;
    } else if (const auto* paint = std::get_if<Layer3DPaintCommand>(&record)) {
      if (paint->particles) { if (!retained(paint->particles->artboard)) return false; continue; }
      if (!same(paint->operation == Layer3DPaintOperation::draw_item ? remap.items : remap.paint_scopes, paint->index)) return false;
    }
  }
  return true;
}
}  // namespace

void remap_evaluated_occurrences(EvaluatedOccurrences& records, const Layer3DSceneRemap& remap) {
  // Avoid copying every record (and its item lists) for an identity remap.
  if (remap_keeps_occurrences(records, remap)) {
    for (auto& record : records)
      if (auto* paint = std::get_if<Layer3DPaintCommand>(&record)) paint->matching = kLayer3DNoIndex;
    return;
  }
  EvaluatedOccurrences result;
  std::vector<bool> boundaries;
  for (auto record : records) {
    if (auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
      const bool keep = std::ranges::find(remap.retained_artboards, boundary->context.artboard) != remap.retained_artboards.end() &&
          boundary->paint_scope < remap.paint_scopes.size() && remap.paint_scopes[boundary->paint_scope].has_value();
      boundaries.push_back(keep);
      if (!keep) continue;
      boundary->paint_scope = *remap.paint_scopes[boundary->paint_scope];
      if (remap.output_from_source) boundary->source_bounds = transformed_bounds(boundary->source_bounds, *remap.output_from_source);
    } else if (std::holds_alternative<EvaluatedLayerEnd>(record)) {
      if (boundaries.empty()) continue;
      const auto keep = boundaries.back(); boundaries.pop_back(); if (!keep) continue;
    } else if (auto* participant = std::get_if<EvaluatedParticipant>(&record)) {
      if (std::ranges::find(remap.retained_artboards, participant->context.artboard) == remap.retained_artboards.end()) continue;
      std::vector<std::size_t> items;
      for (const auto item : participant->items)
        if (item < remap.items.size() && remap.items[item]) items.push_back(*remap.items[item]);
      participant->items = std::move(items);
    } else if (auto* paint = std::get_if<Layer3DPaintCommand>(&record)) {
      if (paint->particles) {
        if (std::ranges::find(remap.retained_artboards, paint->particles->artboard) == remap.retained_artboards.end()) continue;
        result.push_back(std::move(record)); continue;
      }
      const auto& map = paint->operation == Layer3DPaintOperation::draw_item ? remap.items : remap.paint_scopes;
      if (paint->index >= map.size() || !map[paint->index]) continue;
      paint->index = *map[paint->index]; paint->matching = kLayer3DNoIndex;
    }
    result.push_back(std::move(record));
  }
  records = std::move(result);
}
void append_evaluated_occurrences(EvaluatedOccurrences& destination,
    std::span<const EvaluatedOccurrence> source, std::size_t item_offset, std::size_t scope_offset) {
  // Copy first: callers may append a subspan of destination itself.
  EvaluatedOccurrences copy(source.begin(), source.end());
  for (auto& record : copy) std::visit([&](auto& value) {
    using T = std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T, EvaluatedParticipant>) {
      for (auto& item : value.items) item += item_offset;
    } else if constexpr (std::is_same_v<T, EvaluatedLayerBoundary>) {
      if (value.paint_scope != kLayer3DNoIndex) value.paint_scope += scope_offset;
    } else if constexpr (std::is_same_v<T, Layer3DPaintCommand>) {
      if (value.operation == Layer3DPaintOperation::draw_item) value.index += item_offset;
      else if (value.operation == Layer3DPaintOperation::enter_scope ||
               value.operation == Layer3DPaintOperation::leave_scope) value.index += scope_offset;
      value.matching = kLayer3DNoIndex; // The final publication pairs ordered scope events.
    }
  }, record);
  destination.insert(destination.end(), std::make_move_iterator(copy.begin()), std::make_move_iterator(copy.end()));
}
void expand_evaluated_occurrences(EvaluatedOccurrences& records, const OccurrenceExpansion& edge,
    Uuid artboard, const SpatialMatrix& placement) {
  for (auto& record : records) std::visit([&](auto& value) {
    using T = std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T, EvaluatedParticipant> || std::is_same_v<T, EvaluatedLayerBoundary>) {
      auto& context = value.context;
      context.artboard = artboard;
      context.artboard_from_local = compose(placement, context.artboard_from_local);
      const auto source = context.occurrence.source.empty() ? context.occurrence.owner : context.occurrence.source;
      context.occurrence.expansion_path.insert(context.occurrence.expansion_path.begin(), edge);
      context.occurrence = make_frame_occurrence(context.occurrence.solid_owner, edge.owner, source,
          edge.source_root, edge.index, context.occurrence.member, edge.kind == OccurrenceExpansionKind::generated_slot,
          {}, context.occurrence.expansion_path);
      context.source_root = edge.source_root;
    }
  }, record);
}
void publish_evaluated_occurrences(Layer3DPublicationBuilder& builder,
    std::span<const EvaluatedOccurrence> records) {
  for (const auto& record : records) std::visit([&](const auto& value) {
    using T = std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T, EvaluatedLayerBoundary>) {
      Layer3DScope layer;
      layer.key = {value.context.artboard, value.context.intent_owner, value.context.occurrence};
      layer.settings = value.settings; layer.boundary_scope = value.paint_scope;
      layer.source_bounds = value.source_bounds;
      builder.enter_layer(std::move(layer));
    } else if constexpr (std::is_same_v<T, EvaluatedLayerEnd>) builder.leave_layer();
    else if constexpr (std::is_same_v<T, EvaluatedParticipant>) {
      builder.append_participant({{value.kind, value.context.intent_owner, value.context.occurrence},
          value.items, value.context.artboard_from_local, {}});
    } else builder.append_paint_event(value);
  }, record);
}
void append_occurrence_items(EvaluatedOccurrences& records, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i)
    records.emplace_back(Layer3DPaintCommand{Layer3DPaintOperation::draw_item, i});
}
void translate_evaluated_occurrences(EvaluatedOccurrences& records, const SpatialMatrix& placement) {
  for (auto& record : records) std::visit([&](auto& value) {
    using T = std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T, EvaluatedParticipant> || std::is_same_v<T, EvaluatedLayerBoundary>)
      value.context.artboard_from_local = compose(placement, value.context.artboard_from_local);
  }, record);
}
std::optional<SpatialMatrix> cached_occurrence_world(const EvaluatedOccurrences& records, const Document& document,
    Uuid node) {
  const bool spatial = std::ranges::any_of(records, [](const EvaluatedOccurrence& record) {
    return std::holds_alternative<EvaluatedParticipant>(record) ||
        std::holds_alternative<EvaluatedLayerBoundary>(record);
  });
  if (!spatial) return std::nullopt;
  // A role without a spatial world was placed at the identity (complete_node_occurrences).
  return spatial_world(document, node).value_or(SpatialMatrix{});
}
bool cached_occurrence_world_follows(const std::optional<SpatialMatrix>& cached, const Document& document,
    Uuid node, const SpatialMatrix& shift) {
  if (!cached) return true;
  const auto current = spatial_world(document, node).value_or(SpatialMatrix{});
  const auto near = [](const SpatialMatrix& a, const SpatialMatrix& b) {
    for (std::size_t i = 0; i < a.m.size(); ++i) {
      const double scale = std::max({1.0, std::abs(a.m[i]), std::abs(b.m[i])});
      if (std::abs(a.m[i] - b.m[i]) > 1e-9 * scale) return false;
    }
    return true;
  };
  return near(current, compose(shift, *cached));
}
void reference_evaluated_occurrences(EvaluatedOccurrences& records, const Document& document,
                                    Uuid instance, Uuid source, Uuid artboard) {
  const auto from = spatial_world(document, source);
  const auto to = spatial_world(document, instance);
  const auto inverse_source = from ? inverse(*from) : std::nullopt;
  if (!to || !inverse_source) { records.clear(); return; }
  expand_evaluated_occurrences(records, {OccurrenceExpansionKind::instance_reference, instance, source, 0},
      artboard, compose(*to, *inverse_source));
}
void complete_node_occurrences(EvaluatedOccurrences& records, const Document& document,
    Uuid node, Uuid artboard, AffineTransform node_matrix, std::size_t item_count, bool visible) {
  if (!visible) { records.clear(); return; }
  if (document.enabled_of(node) == false) {
    const auto* group = document.find_group(node);
    if (!group || !group->particles_3d) records.clear();
    return;
  }
  if (records.empty()) append_occurrence_items(records, item_count);
  const auto* layer = document.layers_3d.find(node);
  const auto kind = document.planes.plane(node) ? std::optional{Layer3DParticipantKind::catcher}
      : document.area_lights.area_light(node) ? std::optional{Layer3DParticipantKind::area_light} : std::nullopt;
  if (!layer && !kind) return;
  auto placement = spatial_world(document, node).value_or(SpatialMatrix{});
  // Layout and translated cache hits can change the evaluated flat placement.
  if (const auto world = document.world_matrix(node)) {
    const auto* board = document.find_artboard(artboard);
    const auto inverse_board = board ? inverse(affine_from(board->transform)) : std::nullopt;
    if (inverse_board) {
      const auto old_position = transform_point(*inverse_board, {world->tx, world->ty});
      const auto new_position = transform_point(*inverse_board, {node_matrix.tx, node_matrix.ty});
      AffineTransform shift; shift.tx = new_position.x - old_position.x; shift.ty = new_position.y - old_position.y;
      placement = compose(spatial_matrix(shift), placement);
    }
  }
  EvaluatedOccurrenceContext context{artboard, node, node, make_frame_occurrence({}, node, {}, {}, 0, 0, false, {}), placement};
  if (kind) records.insert(records.begin(), EvaluatedParticipant{context, *kind, {}});
  if (layer) {
    records.insert(records.begin(), EvaluatedLayerBoundary{std::move(context), *layer, kLayer3DNoIndex, {}});
    records.emplace_back(EvaluatedLayerEnd{});
  }
}
}  // namespace vecto::core
