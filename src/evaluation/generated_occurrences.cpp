#include "generated_occurrences.hpp"
#include "automata_evaluator.hpp"
#include "clone_space_sources.hpp"
#include "layer_3d_occurrences.hpp"
#include "cloner_placement_evaluator.hpp"
#include "curve_reference.hpp"
#include "effector_field_evaluator.hpp"
#include "generated_selection_evaluation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <algorithm>

namespace vecto::core {
namespace {
// One frame's version of the Cloner's sources: the current frame's, or a Time Offset frame's.
struct SourceSet final {
  const std::vector<DrawItem>* items{};
  AffineTransform inverse;  // the Cloner's world inverse at the sources' frame
  std::vector<Rect> bounds;
  std::vector<std::optional<double>> baselines;
  std::vector<bool> has_bounds;
  // Sources bucketed by instance source, so output stays O(occurrences + emitted items)
  // instead of O(occurrences x sources).
  std::vector<std::vector<std::size_t>> by_index;
  std::vector<std::optional<AffineTransform>> root_matrices;  // per item
  // Per source: its root's pivot (transform origin) in Cloner space.
  std::vector<std::optional<Point>> pivots;
  const std::vector<bool>* unshifted{};
};

void index_sources(SourceSet& set, std::uint32_t source_count) {
  set.bounds.assign(source_count, {});
  set.baselines.assign(source_count, std::nullopt);
  set.has_bounds.assign(source_count, false);
  set.by_index.assign(source_count, {});
  for (std::size_t item = 0; item < set.items->size(); ++item) {
    const auto& source = (*set.items)[item];
    const auto index = source.instance_source_index;
    if (index >= set.by_index.size()) set.by_index.resize(std::size_t{index} + 1);
    set.by_index[index].push_back(item);
    if (index >= source_count) continue;
    const auto local = transformed_bounds(source.visual_bounds, set.inverse);
    set.bounds[index] = set.has_bounds[index] ? united(set.bounds[index], local) : local;
    set.has_bounds[index] = true;
    if (source.text_layout && !source.text_layout->lines.empty() &&
        !set.baselines[index]) {
      const auto world_baseline = transform_point(source.world_matrix,
          {source.local_bounds.x + source.local_bounds.width * 0.5,
           source.text_layout->lines.front().baseline});
      set.baselines[index] = transform_point(set.inverse, world_baseline).y;
    }
  }
}

// Each item's source root, resolved once.
// A source root's world matrix in the frame the Cloner is evaluated in. An Instance
// evaluates its source Cloner at the Instance's matrix, not the document's.
std::optional<AffineTransform> evaluated_root_matrix(const Document& document, const Uuid& cloner,
                                                     AffineTransform cloner_matrix, const Uuid& root) {
  const auto world = document.world_matrix(root);
  const auto cloner_world = document.world_matrix(cloner);
  if (!world || !cloner_world || *cloner_world == cloner_matrix) return world;
  const auto cloner_inverse = inverse(*cloner_world);
  return cloner_inverse ? std::optional{compose(cloner_matrix, compose(*cloner_inverse, *world))} : std::nullopt;
}

void resolve_root_matrices(SourceSet& set, const Document& document, const Uuid& cloner,
                           AffineTransform cloner_matrix) {
  set.root_matrices.reserve(set.items->size());
  for (const auto& source : *set.items) {
    const auto& item_source = source.source.text().empty() ? source.owner : source.source;
    const auto root = source.instance_source_root.text().empty() ? item_source
                                                                : source.instance_source_root;
    set.root_matrices.push_back(evaluated_root_matrix(document, cloner, cloner_matrix, root));
  }
}

void index_pivots(SourceSet& set, const Document& document) {
  set.pivots.assign(set.bounds.size(), std::nullopt);
  for (std::size_t index = 0; index < set.pivots.size(); ++index) {
    if (set.by_index[index].empty()) continue;
    const auto item = set.by_index[index].front();
    const auto& root = (*set.items)[item].instance_source_root;
    const auto* transform = root.text().empty() ? nullptr : document.transform_of(root);
    if (transform && item < set.root_matrices.size() && set.root_matrices[item])
      set.pivots[index] = transform_point(set.inverse,
          transform_point(*set.root_matrices[item], transform->origin));
  }
}

// The source point Reset Coordinates puts on the clone slot: the source's pivot,
// so its position is replaced but its pivot offset is kept. Bounds center only
// when the source has no resolvable pivot.
Point slot_point(const SourceSet& set, std::size_t index, bool use_baseline) {
  const auto& bounds = set.bounds[index];
  const auto pivot = set.pivots[index].value_or(
      Point{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5});
  return {pivot.x, use_baseline ? set.baselines[index].value_or(pivot.y) : pivot.y};
}
}  // namespace

std::vector<DrawItem> evaluate_cloner(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& cloner,
    const Uuid& owner, AffineTransform cloner_matrix,
    AffineTransform cloner_inverse, std::vector<DrawItem> sources,
    EvaluationMetrics& update, std::optional<EvaluationWarning>& nonfatal_warning, const PointSourceResolver& points, const GeometryReferenceResolver& geometry, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio, EvaluatedOccurrences* occurrences,
    std::span<const EvaluatedOccurrences> source_occurrences, const TimeShiftedSourceResolver& time_shifted, AutomataEvaluationState* automata) {
  if (occurrences) occurrences->clear();
  const auto* clone_sources = eval.clone_sources && eval.clone_sources->cloner == cloner.id ? eval.clone_sources : nullptr;
  std::uint32_t clone_source_count{};
  if (clone_sources)
    for (std::size_t index = 0; index < clone_sources->roots.size(); ++index)
      if (!clone_sources->roots[index].text().empty()) clone_source_count = static_cast<std::uint32_t>(index + 1);
  if ((sources.empty() && source_occurrences.empty() && !clone_source_count) ||
      cloner.cloner_viewport_display == ClonerViewportDisplay::off)
    return {};
  // Children with neither draw items nor occurrence records (Effectors, Fields,
  // Forces) are not clone sources; counting them assigns members to empty slots.
  std::uint32_t source_count{};
  for (std::size_t index = 0; index < source_occurrences.size(); ++index)
    if (!source_occurrences[index].empty()) source_count = static_cast<std::uint32_t>(index + 1);
  for (const auto& source : sources)
    source_count = std::max(source_count, source.instance_source_index + 1);
  source_count = std::max(source_count, clone_source_count);
  if (source_count == 0) return {};

  SourceSet current;
  current.items = &sources;
  current.inverse = cloner_inverse;
  index_sources(current, source_count);
  const auto& source_bounds = current.bounds;
  const auto& source_baselines = current.baselines;
  std::vector<Rect> centered_source_bounds;
  centered_source_bounds.reserve(source_bounds.size());
  for (const auto& bounds : source_bounds)
    centered_source_bounds.push_back({-bounds.width * 0.5, -bounds.height * 0.5,
                                      bounds.width, bounds.height});
  const GeometryReferenceResolver curves = eval.curves || !geometry ? GeometryReferenceResolver{[&](const Uuid& id) {
    std::vector<DrawItem> items;
    DrawItem item; item.path = evaluated_curve_reference(eval, document, id);
    if (item.path) items.push_back(std::move(item));
    return items;
  }} : geometry;
  auto placements = evaluate_cloner_placements(
      document, cloner, cloner_inverse, centered_source_bounds, points, curves,
      cloner.kind == GenerateModifierKind::automata ? EvaluationQuality::final : EvaluationQuality::preview, time_seconds);
  if (placements.warning)
    nonfatal_warning = EvaluationWarning{cloner.id, *placements.warning, false};
  const auto count = static_cast<std::uint32_t>(placements.transforms.size());
  if (count == 0) return {};
  const bool baseline_requested = std::ranges::any_of(
      cloner.cloner_effectors, [&](const EffectorAssignment& assignment) {
        const auto* effector = document.find_effector(assignment.effector_id);
        return effector && effector->enabled && assignment.strength != 0.0 &&
            assignment.member_anchor == GeneratedMemberAnchor::baseline;
      });
  if (baseline_requested && std::ranges::any_of(
          source_baselines, [](const auto& baseline) { return !baseline; }))
    nonfatal_warning = EvaluationWarning{cloner.id,
        "Baseline member pivot requires Text; non-Text copies use Pivot", false};
  resolve_root_matrices(current, document, cloner.id, cloner_matrix);
  index_pivots(current, document);
  // A Clone-space source whose shared pass draws nothing keeps the slot of its authored pivot.
  for (std::size_t index = 0; index < clone_source_count; ++index) {
    const auto& root = clone_sources->roots[index];
    const auto* transform = root.text().empty() || current.pivots[index] ? nullptr : document.transform_of(root);
    if (const auto world = transform ? evaluated_root_matrix(document, cloner.id, cloner_matrix, root) : std::nullopt)
      current.pivots[index] = transform_point(current.inverse, transform_point(*world, transform->origin));
  }
  std::vector<Rect> member_bounds = source_bounds;
  std::vector<std::optional<double>> member_baselines = source_baselines;
  if (cloner.cloner_reset_coordinates) {
    for (std::size_t index = 0; index < member_bounds.size(); ++index) {
      const auto slot = slot_point(current, index, cloner.cloner_use_baseline);
      member_bounds[index].x -= slot.x;
      member_bounds[index].y -= slot.y;
      if (member_baselines[index]) *member_baselines[index] -= slot.y;
    }
  }
  auto anchor_resolver = [member_bounds, member_baselines](
      std::uint32_t, std::uint32_t source, GeneratedMemberAnchor anchor) {
    if (source >= member_bounds.size()) return Point{};
    return resolve_generated_member_anchor(member_bounds[source],
                                           member_baselines[source], anchor);
  };
  if(placements.attributes.empty())placements.attributes.resize(placements.transforms.size());
  for(auto& p:placements.attributes) {
    p.value*=cloner.cloner_value;p.opacity*=cloner.cloner_opacity;
    p.color=modulate_color(p.color,cloner.cloner_color);
  }
  std::shared_ptr<const AutomataSnapshot> snapshot;
  if (cloner.kind == GenerateModifierKind::automata) {
    auto temporary = automata ? nullptr : make_automata_evaluation_state();
    std::optional<std::string> diagnostic;
    snapshot = evaluate_automata(eval, document, cloner, placements, time_seconds,
        automata ? *automata : *temporary, diagnostic);
    if (diagnostic) nonfatal_warning = EvaluationWarning{cloner.id, *diagnostic, false};
    if (!snapshot) return {};
  }
  auto effected = evaluate_cloner_effectors(eval, document, cloner, cloner_inverse,
                                             placements.transforms, placements.random_indices,
                                             source_count, std::move(anchor_resolver), placements.attributes, probe, time_seconds, audio, placements.layout, snapshot,
                                             placements.depths);
  if (effected.warning)
    nonfatal_warning = EvaluationWarning{cloner.id, *effected.warning, false};
  // One shared member budget for the whole output (placements x source items), as the
  // graph Cloner refuses it; nested Cloners each stay within it on their own.
  std::size_t members{};
  for (const auto& state : effected.occurrences)
    if (state.source_index < current.by_index.size()) members += current.by_index[state.source_index].size();
  if (members > kMaximumClonerCount) {
    nonfatal_warning = EvaluationWarning{cloner.id, "Cloner output exceeds " + std::to_string(kMaximumClonerCount) +
        " members; reduce the count or the sources", false};
    return {};
  }
  std::vector<DrawItem> output;
  const std::size_t average = (sources.size() + source_count - 1) / source_count;
  output.reserve(effected.occurrences.size() * average);
  std::vector<Uuid> source_roots(source_count);
  for (std::size_t i = 0; i < source_count; ++i) {
    if (!current.by_index[i].empty()) source_roots[i] = sources[current.by_index[i].front()].instance_source_root;
    if (!source_roots[i].empty() || i >= source_occurrences.size()) continue;
    for (const auto& record : source_occurrences[i]) {
      const auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record);
      const auto* participant = std::get_if<EvaluatedParticipant>(&record);
      if (!boundary && !participant) continue;
      auto root = (boundary ? boundary->context : participant->context).occurrence.owner;
      for (auto parent = document.parent_of(root); parent && *parent != cloner.id; parent = document.parent_of(root)) root = *parent;
      source_roots[i] = root; break;
    }
  }
  // Time Offset: delayed or advanced members use their sources at that frame.
  TimeShiftedBuckets time_buckets;
  std::vector<SourceSet> shifted_sets;
  if (time_shifted && std::ranges::any_of(effected.occurrences, [](const auto& o) { return o.time_offset != 0.0; })) {
    std::vector<double> delays;
    delays.reserve(effected.occurrences.size());
    for (const auto& occurrence_state : effected.occurrences) delays.push_back(occurrence_state.time_offset);
    time_buckets = time_shifted(delays, source_roots);
    if (time_buckets.warning) nonfatal_warning = EvaluationWarning{cloner.id, *time_buckets.warning, false};
    shifted_sets.reserve(time_buckets.buckets.size());
    for (const auto& bucket : time_buckets.buckets) {
      SourceSet set;
      set.items = &bucket->items;
      set.inverse = bucket->cloner_inverse;
      index_sources(set, source_count);
      set.root_matrices = bucket->root_matrices;
      set.unshifted = &bucket->unshifted;
      index_pivots(set, document);
      shifted_sets.push_back(std::move(set));
    }
  }
  // 3D layers and participants keep their records' current-frame placement.
  const auto spatial_source = [&](std::uint32_t index) {
    return index < source_occurrences.size() && std::ranges::any_of(source_occurrences[index], [](const auto& record) {
      return std::holds_alternative<EvaluatedLayerBoundary>(record) || std::holds_alternative<EvaluatedParticipant>(record);
    });
  };
  // Reset Coordinates puts the source's slot point on the member's placement.
  const auto centering = [&](const SourceSet& set, std::uint32_t index) -> std::optional<AffineTransform> {
    if (!cloner.cloner_reset_coordinates || index >= set.has_bounds.size() ||
        (!set.has_bounds[index] && !set.pivots[index])) return std::nullopt;
    const auto slot = slot_point(set, index, cloner.cloner_use_baseline);
    AffineTransform centered;
    centered.tx = -slot.x;
    centered.ty = -slot.y;
    return centered;
  };
  // Clone space: members whose sources sample Fields where the copy is placed. They keep the
  // shared layout (bounds, pivots), so only the sampled geometry differs.
  std::vector<std::vector<DrawItem>> clone_items;
  std::vector<SourceSet> clone_sets;
  std::vector<std::int32_t> clone_set_of;
  if (clone_sources) {
    clone_set_of.assign(effected.occurrences.size(), -1);
    bool offset{}, over_budget{};
    for (std::size_t member = 0; member < effected.occurrences.size(); ++member) {
      const auto& state = effected.occurrences[member];
      if (state.source_index >= current.by_index.size() || spatial_source(state.source_index)) continue;
      if (member < time_buckets.bucket_of.size() && time_buckets.bucket_of[member] >= 0) { offset = true; continue; }
      if (clone_items.size() == kMaxCloneSpaceMembers) { over_budget = true; break; }
      const auto centered = centering(current, state.source_index);
      const auto placed = centered ? compose(state.transform, *centered) : state.transform;
      const auto to_source = inverse(compose(cloner_matrix, compose(placed, cloner_inverse)));
      // The copy's distribution order (before Effectors) chooses its Data Source row (9.2).
      const CloneSpaceChain link{eval.clone_space, cloner.id, to_source.value_or(AffineTransform{}),
                                 state.occurrence_index, count};
      auto items = to_source ? clone_sources->evaluate(link, state.source_index) : std::nullopt;
      if (!items) continue;
      std::erase_if(*items, [&](const DrawItem& item) { return item.instance_source_index != state.source_index; });
      clone_set_of[member] = static_cast<std::int32_t>(clone_items.size());
      clone_items.push_back(std::move(*items));
    }
    clone_sets.reserve(clone_items.size());
    for (const auto& items : clone_items) {
      SourceSet set;
      set.items = &items;
      set.inverse = current.inverse;
      index_sources(set, source_count);
      set.bounds = current.bounds;
      set.baselines = current.baselines;
      set.has_bounds = current.has_bounds;
      set.pivots = current.pivots;
      resolve_root_matrices(set, document, cloner.id, cloner_matrix);
      clone_sets.push_back(std::move(set));
    }
    if (offset)
      nonfatal_warning = EvaluationWarning{cloner.id,
          "Clones with a Time Offset keep their shifted sources; their Individual Field layers act as Same for All", false};
    if (over_budget)
      nonfatal_warning = EvaluationWarning{cloner.id, "Individual Field layers evaluate the first " +
          std::to_string(kMaxCloneSpaceMembers) + " clones separately; later clones act as Same for All", false};
  }
  std::uint32_t member_index{};
  for (const auto& occurrence_state : effected.occurrences) {
    const auto occurrence = occurrence_state.occurrence_index;
    const auto source_index = occurrence_state.source_index;
    const auto& placement = occurrence_state.transform;
    // Simulated and 3D (occurrence-record) sources keep the current frame.
    const auto bucket = member_index < time_buckets.bucket_of.size() ? time_buckets.bucket_of[member_index] : -1;
    const auto* shifted_set = bucket >= 0 ? &shifted_sets[static_cast<std::size_t>(bucket)] : nullptr;
    const bool shifted = shifted_set && !spatial_source(source_index) &&
        !(source_index < shifted_set->unshifted->size() && (*shifted_set->unshifted)[source_index]);
    const auto clone = member_index < clone_set_of.size() ? clone_set_of[member_index] : -1;
    // Shifted and Clone-space members evaluated their own sources.
    const bool rebuilt = shifted || clone >= 0;
    const auto& set = clone >= 0 ? clone_sets[static_cast<std::size_t>(clone)] : shifted ? *shifted_set : current;
    if (source_index >= set.by_index.size()) { ++member_index; continue; }
    const auto occurrence_text = std::to_string(occurrence);
    const auto centering_transform = centering(set, source_index);
    const bool reset = centering_transform.has_value();
    const auto centered = centering_transform.value_or(AffineTransform{});
    const auto local_placement = reset ? compose(placement, centered) : placement;
    // Depth applies only where the clone lives in 3D (a 3D Layer); flat drawing ignores it.
    const auto spatial_placement = has_depth(occurrence_state.depth)
        ? std::optional{compose(member_spatial(placement, occurrence_state.depth), spatial_matrix(centered))}
        : std::nullopt;
    if (occurrences && source_index < source_occurrences.size()) {
      // A rebuilt member's records index its own items.
      EvaluatedOccurrences records;
      if (rebuilt) append_occurrence_items(records, set.by_index[source_index].size());
      else records = source_occurrences[source_index];
      const auto* board = document.owning_artboard(cloner.id);
      const auto board_matrix = board ? affine_from(board->transform) : AffineTransform{};
      const auto board_inverse = inverse(board_matrix).value_or(AffineTransform{});
      const auto delta = compose(board_inverse, compose(cloner_matrix,
          compose(local_placement, compose(cloner_inverse, board_matrix))));
      const auto root = source_roots[source_index].empty() ? cloner.id : source_roots[source_index];
      // The slot acts in the Cloner's own 3D frame (equal to the planar delta without 3D
      // ancestors), so a Cloner turned in depth carries its whole arrangement.
      const auto cloner_spatial = spatial_world(document, cloner.id);
      const auto cloner_spatial_inverse = cloner_spatial ? inverse(*cloner_spatial) : std::nullopt;
      const auto slot = spatial_placement.value_or(spatial_matrix(local_placement));
      const auto spatial_delta = cloner_spatial && cloner_spatial_inverse
          ? compose(*cloner_spatial, compose(slot, *cloner_spatial_inverse))
          : spatial_matrix(delta);
      expand_evaluated_occurrences(records, {OccurrenceExpansionKind::generated_slot, cloner.id, root, occurrence},
          board ? board->id : Uuid{}, spatial_delta);
      append_evaluated_occurrences(*occurrences, records, output.size(), 0);
    }
    // Clone Info (shader-graph.md 5.3): one record per member, shared by its items; an item
    // already inside a nested Cloner composes its own.
    const auto member_count = static_cast<std::uint32_t>(effected.occurrences.size());
    std::shared_ptr<const CloneShading> member_shading;
    for (const auto source_item : set.by_index[source_index]) {
      const auto& source = (*set.items)[source_item];
      DrawItem item = source;
      if (item.clone_shading) {
        item.clone_shading = std::make_shared<const CloneShading>(
            clone_shading(occurrence_state, member_index, member_count, item.clone_shading.get()));
      } else {
        if (!member_shading)
          member_shading = std::make_shared<const CloneShading>(
              clone_shading(occurrence_state, member_index, member_count, nullptr));
        item.clone_shading = member_shading;
      }
      if (rebuilt) {
        // Rebuilt sources stop before this Cloner; it adds its own modifier entry, as for current sources.
        item.modifiers.push_back(cloner.id);
        item.modifier_mappings.push_back({cloner.id,
            {-cloner.grid_width * 0.5, -cloner.grid_height * 0.5, cloner.grid_width, cloner.grid_height}, cloner_matrix});
        if (!current.by_index[source_index].empty())
          item.paint_visible = item.paint_visible && sources[current.by_index[source_index].front()].paint_visible;
      }
      select_generated_member(item, cloner, occurrence);
      auto source_relative = compose(set.inverse, source.world_matrix);
      if (reset) source_relative = compose(centered, source_relative);
      item.world_matrix = compose(cloner_matrix, compose(placement, source_relative));
      item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
      item.owner = owner;
      if (item.source.text().empty()) item.source = source.owner;
      item.generated_instance = true;
      item.instance_index = occurrence;
      item.member_index = member_index;
      item.member_count = static_cast<std::uint32_t>(effected.occurrences.size());
      item.instance_source_index = source_index;
      const auto delta=compose(cloner_matrix,compose(local_placement,set.inverse));
      const auto root=source.instance_source_root.text().empty()?item.source:source.instance_source_root;
      prepend_occurrence_expansion(item, {OccurrenceExpansionKind::generated_slot, cloner.id, root, occurrence});
      for (auto& scope : item.composite_scopes) if (scope.clip || scope.shape_clip) {
        scope.clip_to_world = compose(delta, scope.clip_to_world);
      }
      for(auto& nested:item.clone_occurrences) {
        nested.path=occurrence_text+"/"+nested.path;
        nested.source_to_world=compose(delta,nested.source_to_world);
      }
      if(const auto& root_matrix=set.root_matrices[source_item])
        item.clone_occurrences.push_back({cloner.id,root,occurrence_text,occurrence,
            compose(delta,*root_matrix),local_placement,spatial_placement});
      item.instance_viewport_display = cloner.cloner_viewport_display;
      item.instance_show_index = cloner.cloner_show_indices;
      apply_effector_appearance(item, occurrence_state);
      item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
      item.visual_bounds = padded(item.transformed_bounds, 1.0);
      if (item.appearance_resolved) update_appearance_visual_bounds(item);
      output.push_back(std::move(item));
    }
    ++member_index;
  }
  ++update.generate_evaluations;
  update.cloner_instances += effected.occurrences.size();
  update.cloner_source_items += sources.size();
  update.cloner_transform_updates += output.size();
  update.scene_items_rebuilt += output.size();
  return output;
}

}  // namespace vecto::core
