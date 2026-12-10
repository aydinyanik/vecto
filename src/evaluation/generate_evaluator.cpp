#include "graph_image_sources.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "clone_space_sources.hpp"

#include "vecto/geometry/generate.hpp"
#include "vecto/geometry/maze.hpp"
#include "maze_source.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "../geometry/generated_selection_geometry.hpp"
#include "generated_selection_evaluation.hpp"
#include "cloner_placement_evaluator.hpp"
#include "generated_occurrences.hpp"
#include "automata_evaluator.hpp"
#include "cache_budgets.hpp"
#include "effector_field_evaluator.hpp"
#include "packing_evaluator.hpp"
#include "grid_split_evaluator.hpp"
#include "generate_field_sampling.hpp"
#include "generate_path_dispatch.hpp"
#include "halftone_evaluator.hpp"
#include "speed_lines_evaluator.hpp"
#include "image_trace_evaluator.hpp"
#include "circle_packing_evaluator.hpp"
#include "puzzle_evaluator.hpp"
#include "morph_evaluator.hpp"
#include "knife_evaluator.hpp"
#include "point_loom_evaluator.hpp"
#include "transform_modifier_evaluator.hpp"
#include "modifier_input_evaluation.hpp"
#include "overlap_trim_evaluator.hpp"
#include "vecto/geometry/growth.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <sstream>
#include <unordered_map>

namespace vecto::core {
namespace {

#include "generate_evaluator_cache_key.inc"
#include "connect_nearest_evaluator_helpers.inc"

Color role_color(const GenerateModifierIntent& generate,
                 geometry::GenerateRole role) {
  switch (role) {
    case geometry::GenerateRole::primary: return generate.primary_fill.color;
    case geometry::GenerateRole::secondary: return generate.secondary_fill.color;
    case geometry::GenerateRole::tertiary: return generate.tertiary_fill.color;
  }
  return generate.primary_fill.color;
}

bool preserves_source_appearance(GenerateModifierKind kind) noexcept {
  return kind != GenerateModifierKind::path_outline &&
      kind != GenerateModifierKind::edge_highlight &&
      kind != GenerateModifierKind::sdf_blend &&
      kind != GenerateModifierKind::extrude &&
      kind != GenerateModifierKind::connect_nearest && kind != GenerateModifierKind::bezier_handles &&
      !is_growth_kind(kind);
}

// Bezier Handles paints each part (GenerateRole) with its own entries: entries tagged
// for another part drop out; untagged entries and Style entries paint every part.
void keep_part_entries(const Document& document, const Uuid& owner, geometry::GenerateRole role, DrawItem& item) {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return;
  const auto part = role == geometry::GenerateRole::primary ? AppearancePart::anchors
      : role == geometry::GenerateRole::secondary ? AppearancePart::handles : AppearancePart::lines;
  std::erase_if(item.appearance_program.edit(), [&](const EvaluatedAppearanceEntry& entry) {
    if (entry.tag) return false;
    const auto authored = std::ranges::find(appearance->base_entries, entry.entry, &AppearanceEntry::id);
    return authored != appearance->base_entries.end() && authored->part != AppearancePart::all &&
        authored->part != part;
  });
  update_appearance_visual_bounds(item);
}

const DrawItem* common_source_appearance(const std::vector<DrawItem>& items) {
  if (items.size() == 1) return &items.front();
  if (items.empty() || !items.front().appearance_resolved ||
      !items.front().appearance_layers.empty()) return nullptr;
  const auto& candidate = items.front();
  const bool common = std::ranges::all_of(items, [&](const DrawItem& item) {
    return item.appearance_resolved && item.appearance_layers.empty() &&
        item.appearance_program == candidate.appearance_program &&
        item.style_program == candidate.style_program;
  });
  return common ? &candidate : nullptr;
}

void retain_source_appearance(const DrawItem& source, bool open_path,
                              AffineTransform source_to_output,
                              DrawItem& output) {
  output.appearance_program = source.appearance_program;
  output.style_program = source.style_program;
  output.appearance_layers = source.appearance_layers;
  // Index gradients need the source's collection membership as well as its ramp.
  output.member_index = source.member_index;
  output.member_count = source.member_count;
  output.independent_stroke_contours = source.independent_stroke_contours;
  for (auto& layer : output.appearance_layers) {
    layer.replay_transform = compose(source_to_output, layer.replay_transform);
    if (const auto output_to_layer = inverse(layer.replay_transform)) {
      layer.path = transform_canonical_path(output.path, *output_to_layer);
      layer.geometry_fingerprint = 0;
      layer.clip_to_result = false;
      layer.material_mesh.reset();
    }
  }
  output.appearance_resolved = true;
  if (!open_path) return;

  std::erase_if(output.appearance_program.edit(), [](const EvaluatedAppearanceEntry& entry) {
    return entry.kind == AppearanceEntryKind::fill;
  });
  std::erase_if(output.appearance_layers.edit(), [](const EvaluatedAppearanceLayer& layer) {
    return layer.kind == AppearanceEntryKind::fill;
  });
  for (auto& style : output.style_program) {
    std::erase_if(style.entries.edit(), [](const EvaluatedAppearanceEntry& entry) {
      return entry.kind == AppearanceEntryKind::fill;
    });
  }
}


}  // namespace

std::vector<DrawItem> RectangleEvaluator::apply_generate(
    const Document& document, const GenerateModifierIntent& generate,
    const ArtboardIntent& artboard,
    const Uuid& owner, AffineTransform generate_matrix,
    std::vector<DrawItem> items, EvaluationMetrics& update,
    std::optional<EvaluationWarning>& warning,
    std::optional<EvaluationWarning>& nonfatal_warning,
    bool output_paint_visible, const PointSourceResolver& points, const GeometryReferenceResolver& geometry,
    EvaluatedOccurrences* occurrences, std::span<const EvaluatedOccurrences> source_occurrences) {
  // Rounding reads its Input per corner, the point-level readers point sets per point,
  // the others per contour; Transform reads it in generate_items (modifier_input_evaluation.hpp).
  const bool restricted = generate.enabled && generate_reads_input(generate.kind) &&
      generate.kind != GenerateModifierKind::transform;
  if (!restricted)
    return generate_items(document, generate, artboard, owner, generate_matrix, std::move(items), update, warning,
                          nonfatal_warning, output_paint_visible, points, geometry, occurrences, source_occurrences, {});
  const auto unit = generate.kind == GenerateModifierKind::rounding ? InputUnit::point
      : generate_input_reads_points(generate.kind) ? InputUnit::split_contour_or_points
      : InputUnit::split_contour;
  return with_modifier_input(document, generate.id, unit, std::move(items), [&](RestrictedInput input) {
    return generate_items(document, generate, artboard, owner, generate_matrix, std::move(input.items), update,
                          warning, nonfatal_warning, output_paint_visible, points, geometry, occurrences,
                          source_occurrences, input.residual);
  });
}

std::vector<DrawItem> RectangleEvaluator::generate_items(
    const Document& document, const GenerateModifierIntent& generate,
    const ArtboardIntent& artboard,
    const Uuid& owner, AffineTransform generate_matrix,
    std::vector<DrawItem> items, EvaluationMetrics& update,
    std::optional<EvaluationWarning>& warning,
    std::optional<EvaluationWarning>& nonfatal_warning,
    bool output_paint_visible, const PointSourceResolver& points, const GeometryReferenceResolver& geometry,
    EvaluatedOccurrences* occurrences, std::span<const EvaluatedOccurrences> source_occurrences,
    std::span<const std::shared_ptr<const CanonicalPath>> residual) {
  // A Repeat Step only groups modifiers for its Repeat (hierarchy_node_evaluation.inc).
  if (generate.kind == GenerateModifierKind::repeat_step || capture_extend_input(generate, owner, generate_matrix, items))
    return restore_residual(std::move(items), residual);
  if (generate.kind == GenerateModifierKind::knife) {
    if (!knife_cache_) knife_cache_ = make_knife_cache();
    auto result = evaluate_knife(document, generate, owner, items, quality_, *knife_cache_, update, nonfatal_warning, output_paint_visible);
    if (generate.enabled) {
      ++update.generate_evaluations;
      select_draw_items(result, generate, "generated/result");
    }
    update.scene_items_rebuilt += result.size();
    return result;
  }
  // Transform moves its input as it is, so images, text and appearance pass through intact.
  if (generate.kind == GenerateModifierKind::transform) {
    if (!generate.enabled) return restore_residual(std::move(items), residual);
    ++update.generate_evaluations;
    // Its Input moves selected contours; point sets and Per Point layers move selected points.
    return with_modifier_input(document, generate.id,
        transform_modifier_per_point(generate) ? InputUnit::point : InputUnit::contour_or_points, std::move(items),
        [&](RestrictedInput input) {
          auto result = apply_transform_modifier(eval_context(), document, generate, generate_matrix,
                                                 std::move(input.items), output_paint_visible, nonfatal_warning);
          select_draw_items(result, generate, "generated/result");
          return result;
        });
  }
  if (generate.enabled && generate.kind != GenerateModifierKind::trail && generate.kind != GenerateModifierKind::point_loom &&
      generate.kind != GenerateModifierKind::packing && !clones_child_sources(generate.kind) &&
      generate.kind != GenerateModifierKind::halftone && generate.kind != GenerateModifierKind::image_trace &&
      generate.kind != GenerateModifierKind::speed_lines && generate.kind != GenerateModifierKind::puzzle &&
      std::ranges::any_of(items, [](const auto& item) { return !item.image_key.empty(); })) {
    nonfatal_warning = EvaluationWarning{generate.id, "Generate requires vector geometry; linked images pass through", false};
    return restore_residual(std::move(items), residual);
  }
  ++update.flattened_rows;
  // Bypass preserves source ownership, mappings and appearance unchanged.
  if (!generate.enabled || (generate.kind == GenerateModifierKind::edge_highlight && !output_paint_visible)) return restore_residual(std::move(items), residual);
  if (generate.kind == GenerateModifierKind::overlap_trim) {
    auto output = apply_overlap_trim(eval_context(), document, generate, generate_matrix, items, quality_, nonfatal_warning);
    ++update.generate_evaluations;
    update.scene_items_rebuilt += output.size();
    for (auto& item : output) item.paint_visible = item.paint_visible && output_paint_visible;
    select_draw_items(output, generate, "generated/result");
    return output;
  }
  // Puzzle clips whole child items (images, text, effects) into pieces.
  if (generate.kind == GenerateModifierKind::puzzle) {
    auto result = evaluate_puzzle(eval_context(), document, generate, owner, generate_matrix, items, geometry,
        appearance_probe_resolver(document, generate.id), trim_frame_ / document.timeline(artboard.id).fps,
        sound_audio_resolver(), quality_, nonfatal_warning, puzzle_cache_);
    for (auto& item : result) item.paint_visible = item.paint_visible && output_paint_visible;
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    return result;
  }
#include "maze_solution_dispatch.inc"
  if (generate.kind == GenerateModifierKind::trail) {
    auto output = apply_trail(document, generate, artboard, owner, generate_matrix, items, points,
                              nonfatal_warning, output_paint_visible);
    ++update.generate_evaluations;
    update.scene_items_rebuilt += output.size();
    select_draw_items(output, generate, "generated/result");
    return output;
  }
  if (generate.kind == GenerateModifierKind::image_trace) {
    if (image_trace_source_capture_) {
      for (auto& item:items) item.paint_visible=output_paint_visible;
      return restore_residual(std::move(items), residual);
    }
    bind_image_trace_history(document, artboard.id, items);
    auto result = evaluate_image_trace(eval_context(), document, generate, owner, generate_matrix, items,
        appearance_probe_resolver(document, generate.id), trim_frame_ / document.timeline(artboard.id).fps,
        sound_audio_resolver(), appearance_probe_renderer_, quality_, update, nonfatal_warning, image_trace_cache_);
    for (auto& item : result) item.paint_visible = output_paint_visible;
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    return result;
  }
  if (generate.kind == GenerateModifierKind::point_loom) {
    auto output = evaluate_point_loom(eval_context(), document, generate, artboard, owner,
        generate_matrix, items, points, quality_, nonfatal_warning, output_paint_visible);
    apply_loom_rope_scene(generate, output, output_paint_visible);
    ++update.generate_evaluations;
    update.scene_items_rebuilt += output.size();
    select_draw_items(output, generate, "generated/result");
    // Loom adds connections to its sources. Retain each child's ownership,
    // appearance and paint visibility, including hidden geometry used for sampling.
    output.insert(output.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
    return output;
  }
  for (auto& item : items) {
    if (generate.kind == GenerateModifierKind::edge_highlight) continue;
    item.modifiers.push_back(generate.id);
    item.modifier_mappings.push_back({generate.id,
        {-generate.grid_width * 0.5, -generate.grid_height * 0.5,
         generate.grid_width, generate.grid_height}, generate_matrix});
  }
  const auto cloud_sources = connect_point_cloud_sources(document, generate);
#include "circle_packing_dispatch.inc"
  if (generate.kind == GenerateModifierKind::halftone) {
    auto result = evaluate_halftone(eval_context(), document, generate, owner, generate_matrix, geometry,
        reference_appearance_resolver(document, generate.id), appearance_probe_resolver(document, generate.id), trim_frame_ / document.timeline(artboard.id).fps, sound_audio_resolver(), nonfatal_warning, halftone_cache_);
    for (auto& item : result) item.paint_visible = output_paint_visible;
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    return result;
  }
  if (generate.kind == GenerateModifierKind::speed_lines) {
    // Children are consumed as the Along Path guide, never drawn.
    const double fps = document.timeline(artboard.id).fps;
    auto result = evaluate_speed_lines(eval_context(), document, generate, owner, generate_matrix, items, trim_frame_,
        fps > 0 ? trim_frame_ / fps : 0., quality_, appearance_probe_resolver(document, generate.id), sound_audio_resolver(),
        nonfatal_warning);
    for (auto& item : result) item.paint_visible = output_paint_visible;
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    return result;
  }
  const bool has_cloud_points = !cloud_sources.empty();
  // Clone-space copies evaluate their own sources even when the shared pass draws nothing.
  const bool clone_sources = eval_context().clone_sources && eval_context().clone_sources->cloner == generate.id;
  if (items.empty() && source_occurrences.empty() && !has_cloud_points && generate.kind != GenerateModifierKind::maze &&
      !clone_sources) {
    // Follows from the children's (cached) output; it never hides an earlier warning's kind.
    if (generate.enabled)
      nonfatal_warning = EvaluationWarning{generate.id,
          generate.kind == GenerateModifierKind::cloner
              ? "Cloner has no source children"
              : std::string(generate_modifier_kind_name(generate.kind)) +
                    " has no eligible geometry", false, !nonfatal_warning || nonfatal_warning->deterministic};
    return restore_residual(std::move(items), residual);
  }
  const auto generate_inverse = inverse(generate_matrix);
  if (!generate_inverse) {
    warning = EvaluationWarning{generate.id,
        "Generate modifier transform cannot be inverted", true};
    return {};
  }
  if (generate.kind == GenerateModifierKind::morph) {
    if (!morph_cache_) morph_cache_ = make_morph_cache();
    auto result = evaluate_morph(eval_context(), document, generate, owner, generate_matrix,
        items, *morph_cache_, update, nonfatal_warning, output_paint_visible);
    if (document.appearance.appearance_of(generate.id))
      for (auto& item : result) apply_appearance_program(document, generate.id, item, &nonfatal_warning);
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    select_draw_items(result, generate, "generated/result");
    return result;
  }
  if (generate.kind == GenerateModifierKind::packing) {
    if(!packing_cache_)packing_cache_=make_packing_cache();
    auto result = evaluate_packing(eval_context(), document, generate, owner, generate_matrix,
                                  items, nonfatal_warning, packing_cache_.get());
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    select_generated_instances(result, generate);
    return result;
  }
  if (clones_child_sources(generate.kind)) {
    if (generate.kind == GenerateModifierKind::automata && !automata_state_) automata_state_ = make_automata_evaluation_state();
    const TimeShiftedSourceResolver time_shifted = [&](std::span<const double> delays, std::span<const Uuid> roots) {
      return time_shifted_cloner_sources(document, generate, delays, roots);
    };
    auto output = evaluate_cloner(eval_context(), document, generate, owner, generate_matrix,
                                  *generate_inverse, std::move(items), update,
                                  nonfatal_warning, points, geometry,appearance_probe_resolver(document,owner),
                                  trim_frame_ / document.timeline(artboard.id).fps, sound_audio_resolver(), occurrences, source_occurrences,
                                  time_shifted, automata_state_.get());
    if (document.appearance.appearance_of(generate.id)) {
      for (auto& item : output) {
        DrawItem cloner_appearance = item;
        std::optional<EvaluationWarning> local_warning;
        apply_appearance_program(document, generate.id, cloner_appearance,
                                 &local_warning);
        ++update.appearance_resolutions;
        if (local_warning && !nonfatal_warning)
          nonfatal_warning = std::move(local_warning);
        if (!cloner_appearance.appearance_program.empty())
          item.appearance_program.insert(item.appearance_program.end(),
              std::make_move_iterator(cloner_appearance.appearance_program.begin()),
              std::make_move_iterator(cloner_appearance.appearance_program.end()));
        if (!cloner_appearance.style_program.empty())
          item.style_program.insert(item.style_program.end(),
              std::make_move_iterator(cloner_appearance.style_program.begin()),
              std::make_move_iterator(cloner_appearance.style_program.end()));
        item.appearance_resolved = true;
        update_appearance_visual_bounds(item);
      }
    }
    select_generated_instances(output, generate);
    return output;
  }

  std::vector<Point> connect_points;
  if (generate.kind == GenerateModifierKind::connect_nearest || is_growth_kind(generate.kind)) {
    for (const auto* cloud : cloud_sources) {
      const auto cloud_world = document.world_matrix(cloud->id);
      const auto output = points ? points(cloud->id) : nullptr;
      if (!cloud_world || !output) continue;
      if (output->warning) nonfatal_warning = EvaluationWarning{cloud->id, *output->warning, false};
      const auto relative = compose(*generate_inverse, *cloud_world);
      for (const auto& point : output->points) {
        connect_points.push_back(transform_point(relative, point.position));
        if (connect_points.size() > kMaximumPointCloudPoints) break;
      }
      if (connect_points.size() > kMaximumPointCloudPoints) break;
    }
  }

#include "maze_cutter_inputs.inc"
  std::vector<CanonicalPath> local_paths;
  local_paths.reserve(items.size());
  std::vector<const DrawItem*> local_path_items;
  local_path_items.reserve(items.size());
  std::unordered_map<std::string, std::uint64_t> sdf_source_indices;
  std::vector<std::uint64_t> sdf_logical_sources;
  for (std::size_t input_index=0; input_index<maze_source_count; ++input_index) {
    const auto& item=items[input_index];
    if (!item.path) continue;
    const auto transformed = transform_canonical_path(
        generate.kind == GenerateModifierKind::maze ? maze_source_path(document, generate, item) : item.path,
        compose(*generate_inverse, item.world_matrix));
    if (!transformed) continue;
    update.generate_input_segments += segment_count(*transformed);
    local_paths.push_back(*transformed);
    for (const auto& selection : item.instance_selections)
      select_path(local_paths.back(), selection.owner, selection.key);
    local_path_items.push_back(&item);
    if (generate.kind != GenerateModifierKind::sdf_blend) continue;

    // Match the reference's logical-source grouping: multiple geometry parts
    // from one object hard-union before distinct objects enter the smooth min.
    // Cloner occurrences remain separate sources even when they share geometry.
    std::string source_key = item.owner.text() + '|' + item.source.text();
    if (item.generated_instance)
      source_key += '|' + std::to_string(item.instance_index) + ':' +
          std::to_string(item.instance_source_index);
    const auto logical_source = sdf_source_indices.try_emplace(
        std::move(source_key), static_cast<std::uint64_t>(sdf_source_indices.size())).first;
    sdf_logical_sources.push_back(logical_source->second);
  }

  geometry::GenerateEvaluationContext generate_context;
  generate_context.quality = quality_;
  // Points the Input left unselected; only point-level reading marks them.
  if (generate.kind == GenerateModifierKind::rounding || generate_input_reads_points(generate.kind))
    generate_context.input_held =[id = generate.id](const CanonicalPath& path, std::size_t element) {
      return input_unaffected(path, id, element);
    };
  generate_context.host_to_document = generate_matrix;
  const auto extend_samples = sample_extend_inputs(generate, owner, local_path_items, nonfatal_warning);
  generate_context.extend_samples = extend_samples;
  Point field_sample{};
  if (!local_paths.empty()) {
    Rect bounds = local_paths.front().bounds;
    for (std::size_t index = 1; index < local_paths.size(); ++index)
      bounds = united(bounds, local_paths[index].bounds);
    field_sample = {bounds.x + bounds.width * 0.5,
                    bounds.y + bounds.height * 0.5};
  } else if (!connect_points.empty()) {
    Point minimum = connect_points.front();
    Point maximum = minimum;
    for (const Point point : connect_points) {
      minimum.x = std::min(minimum.x, point.x);
      minimum.y = std::min(minimum.y, point.y);
      maximum.x = std::max(maximum.x, point.x);
      maximum.y = std::max(maximum.y, point.y);
    }
    field_sample = {(minimum.x + maximum.x) * 0.5,
                    (minimum.y + maximum.y) * 0.5};
  }
  std::vector<FieldSampleIndex> field_members;
  field_members.reserve(local_path_items.size());
  for (std::size_t index = 0; index < local_path_items.size(); ++index)
    field_members.push_back(field_sample_index(*local_path_items[index], index, local_path_items.size()));
  GenerateFieldSampling field_sampling(generate, local_paths, std::move(field_members), field_sample);
  if (!field_sampling.bind(eval_context(), document, *generate_inverse, generate_context)) {
    nonfatal_warning = EvaluationWarning{generate.id,
        "Modifier Field stack could not be prepared; source is shown", false};
    return restore_residual(std::move(items), residual);
  }

  const auto operation_intent = field_sampling.sampled_intent(field_sample);

  geometry::GenerateResult generated;
  std::optional<std::string> connect_effector_warning;
  constexpr std::size_t kSegmentBudget = 100'000;
  generate_context.time_seconds = trim_frame_ / document.timeline(artboard.id).fps;
  bool cache_allowed = extend_samples.empty() && generate.field_assignments.empty() &&
      (generate.kind != GenerateModifierKind::connect_nearest ||
       generate.cloner_effectors.empty());
  // Uncacheable evaluations never look up or store, so skip building the key.
  const auto cache_key = cache_allowed ? generate_cache_key(
      operation_intent, items, connect_points, *generate_inverse, quality_,
      generate_context.time_seconds) : ContentFingerprint{};
#include "generate_evaluator_cache_lookup.inc"

  if (!cache_hit) {
    // Index-driven curve operations evaluate whole input elements independently.
    // All contours of an element share its gradient Index membership. Aggregate
    // operations retain their collective input semantics.
    if (field_sampling.per_curve()) {
      generated = field_sampling.evaluate_per_curve(extend_samples, kSegmentBudget);
    } else {
      GeneratePathInputs path_inputs{&local_paths, sdf_logical_sources, connect_points,
          maze_rectangle_fallback, local_cutters, {}};
      if (operation_intent.kind == GenerateModifierKind::connect_nearest)
        path_inputs.connect_effect = connect_nearest_point_effect(eval_context(), document, operation_intent,
            *generate_inverse, connect_effector_warning, appearance_probe_resolver(document, owner),
            generate_context.time_seconds, sound_audio_resolver());
      auto dispatch = evaluate_generate_paths(path_inputs, operation_intent, kSegmentBudget, generate_context);
      if (dispatch.aggregate_failed) {
        nonfatal_warning = EvaluationWarning{generate.id,
            "Path Outline could not combine its contributors; source is shown", false};
        return restore_residual(std::move(items), residual);
      }
      if (dispatch.warning) {
        nonfatal_warning = EvaluationWarning{generate.id, *dispatch.warning, false};
        cache_allowed = false;
      }
      generated = std::move(dispatch.generated);
    }
  }
  if (!cache_hit) ++update.generate_evaluations;
  if (generated.warning) {
    nonfatal_warning = EvaluationWarning{generate.id, *generated.warning, false};
    cache_allowed = false;
  }
  if (generated.overflow) {
    ++update.generate_overflows;
    // The plain budget fallback follows from the inputs (see EvaluationWarning::deterministic).
    const bool budget_only = !generated.warning && !connect_effector_warning;
    nonfatal_warning = EvaluationWarning{generate.id,
        generated.warning.value_or(connect_effector_warning.value_or(
             "Generator output exceeded the 100000 segment safety budget; source is shown")),
        false, budget_only && (!nonfatal_warning || nonfatal_warning->deterministic)};
    return restore_residual(std::move(items), residual);
  }

  if (generated.paths.empty()) {
    // Extrude's front is always the unchanged source. Disabling both generated
    // part classes is therefore a valid source-only result.
    if (generate.kind == GenerateModifierKind::extrude ||
        generate.kind == GenerateModifierKind::edge_highlight) return restore_residual(std::move(items), residual);
    // A zero-width or out-of-bounds Trim is a valid empty result, not an
    // evaluation failure. Returning the source here made crossed/equal slider
    // handles flash the complete untrimmed path during a drag.
    if (generate.kind == GenerateModifierKind::bezier_handles && !generate.bezier_handles.show_source)
      return {};
    if (generated.valid_empty) return restore_residual(std::move(items), residual, false);
    nonfatal_warning = EvaluationWarning{generate.id,
        "Generate modifier produced no eligible geometry; source is shown", false};
    return restore_residual(std::move(items), residual);
  }
#include "generate_evaluator_cache_store.inc"
  const auto stroke_template = std::ranges::find_if(items, [](const DrawItem& item) {
    return item.role == DrawRole::stroke && item.stroke.has_value();
  });
  const DrawItem* appearance_template = preserves_source_appearance(generate.kind)
      ? common_source_appearance(items) : nullptr;
  std::vector<DrawItem> output;
  output.reserve(generated.paths.size() +
                  (generate.kind == GenerateModifierKind::path_outline ||
                   generate.kind == GenerateModifierKind::edge_highlight ||
                   generate.kind == GenerateModifierKind::extrude
                      ? items.size() : 0));
  std::shared_ptr<const CanonicalPath> maze_solution;
  if (generate.kind == GenerateModifierKind::maze && generated.paths.size()>1)
    maze_solution = cached_paths.size()>1 ? cached_paths[1] : std::make_shared<const CanonicalPath>(generated.paths[1].path);
  std::size_t generated_index{};
  // Path Outline and Extrude return their sources below, which keep their unselected contours.
  // Bezier Handles overlays its sources while Show Source is on and hides them otherwise.
  const bool bezier_handles = generate.kind == GenerateModifierKind::bezier_handles;
  const bool overlay = generate.kind == GenerateModifierKind::path_outline || generate.kind == GenerateModifierKind::extrude ||
      (bezier_handles && generate.bezier_handles.show_source);
  std::vector<bool> residual_merged(residual.size(), overlay || bezier_handles);
  for (auto& generated_path : generated.paths) {
    const auto index=generated_index++;
    if (generate.kind == GenerateModifierKind::maze && generated_path.role == geometry::GenerateRole::secondary && !generate.maze.show_solution) continue;
    // Keep the cached identity: replacing it on every timeline sample defeats
    // downstream arc-length, stroke and Ganesh path-resource reuse. Selection
    // publication can differ independently of the cached geometry, so the
    // tagged output is recorded once per cache entry and reused on hits.
    auto* const tagged = selection_cache && index < selection_cache->paths.size()
        ? &selection_cache->paths[index].selected : nullptr;
    std::shared_ptr<const CanonicalPath> path;
    if (tagged && *tagged) {
      path = *tagged;
    } else {
      geometry::select_generated_output(generated_path, generate);
      path = index < cached_paths.size() &&
          *cached_paths[index] == generated_path.path ? cached_paths[index] :
          std::make_shared<const CanonicalPath>(std::move(generated_path.path));
      if (tagged) *tagged = path;
    }
    // Unselected contours of a Path Offset input stay in its path, keeping holes holes.
    if (generated_path.source_index && *generated_path.source_index < local_path_items.size()) {
      const auto input_index = static_cast<std::size_t>(local_path_items[*generated_path.source_index] - items.data());
      if (input_index < residual.size() && residual[input_index] && !residual_merged[input_index]) {
        residual_merged[input_index] = true;
        if (const auto rest = transform_canonical_path(residual[input_index],
                                                       compose(*generate_inverse, items[input_index].world_matrix))) {
          auto combined = *path;
          append_contours(combined, *rest);
          path = std::make_shared<const CanonicalPath>(std::move(combined));
        }
      }
    }
    update.generate_output_segments += segment_count(*path);
    DrawItem item{owner, std::move(path), {},
                  decompose(generate_matrix).value_or(TransformIntent{}),
                  role_color(generate, generated_path.role), artboard.id};
    item.world_matrix = generate_matrix;
    if (generated_path.role == geometry::GenerateRole::primary) item.maze_solution = maze_solution;
    item.paint_visible = output_paint_visible;
    if (generate.kind == GenerateModifierKind::edge_highlight && (generate.opacity != 1.0 ||
        (generate.blend_mode != BlendMode::normal && generate.blend_mode != BlendMode::pass_through)))
      item.composite_scopes.push_back({generate.id, generate.opacity, generate.blend_mode});
    if (owner != generate.id || generate.kind == GenerateModifierKind::edge_highlight) item.source = generate.id;
    const bool open_path = std::ranges::none_of(item.path->elements,
        [](const PathElement& element) { return element.verb == PathVerb::close; });
    const DrawItem* source_appearance = appearance_template;
    AffineTransform source_to_output;
    if (source_appearance)
      source_to_output = compose(*generate_inverse, source_appearance->world_matrix);
    if (preserves_source_appearance(generate.kind) &&
        generated_path.source_index &&
        *generated_path.source_index < local_path_items.size()) {
      source_appearance = local_path_items[*generated_path.source_index];
      source_to_output = compose(*generate_inverse,
                                 source_appearance->world_matrix);
    }
    item.local_bounds = item.path->bounds;
    if (generate.kind == GenerateModifierKind::maze && generated_path.role == geometry::GenerateRole::secondary) {
      item.role = DrawRole::stroke;
      item.color = {220, 45, 55, 255};
      item.stroke = StrokeIntent{generate.secondary_fill.id, item.color, 1.5, StrokeCap::round};
    } else if ((generate.kind == GenerateModifierKind::path_outline || generate.kind == GenerateModifierKind::maze ||
         generate.kind == GenerateModifierKind::sdf_blend ||
         generate.kind == GenerateModifierKind::edge_highlight ||
         generate.kind == GenerateModifierKind::extrude ||
         generate.kind == GenerateModifierKind::connect_nearest || bezier_handles || is_growth_kind(generate.kind)) &&
        document.appearance.appearance_of(generate.id)) {
      std::optional<EvaluationWarning> local_warning;
      apply_appearance_program(document, generate.id, item, &local_warning);
      if (bezier_handles) keep_part_entries(document, generate.id, generated_path.role, item);
      ++update.appearance_resolutions;
      if (local_warning && !nonfatal_warning)
        nonfatal_warning = std::move(local_warning);
    } else if (source_appearance && (source_appearance->appearance_resolved ||
                                    !source_appearance->appearance_layers.empty())) {
      retain_source_appearance(*source_appearance, open_path,
                               source_to_output, item);
    } else if (open_path && stroke_template != items.end()) {
      item.role = DrawRole::stroke;
      item.stroke = stroke_template->stroke;
    }
    if (generate.kind == GenerateModifierKind::trim) {
      const bool stable = generated_path.member_slot && generated.member_slots;
      item.member_index = stable ? *generated_path.member_slot : static_cast<std::uint32_t>(output.size());
      item.member_count = stable ? generated.member_slots : static_cast<std::uint32_t>(generated.paths.size());
    }
    if (generate.kind == GenerateModifierKind::triangulate ||
        generate.kind == GenerateModifierKind::delaunay ||
        (generate.kind == GenerateModifierKind::grid_split && !open_path && grid_shared_borders(operation_intent)))
      item.independent_stroke_contours = true;
    if (item.role == DrawRole::stroke && item.stroke)
      item.local_bounds = padded(item.local_bounds, item.stroke->width * 0.5);
    item.transformed_bounds = transformed_bounds(item.local_bounds, generate_matrix);
    item.visual_bounds = padded(item.transformed_bounds, 1.0);
    if (item.appearance_resolved) update_appearance_visual_bounds(item);
    item.modifiers.push_back(generate.id);
    item.modifier_mappings.push_back({generate.id,
        {-generate.grid_width * 0.5, -generate.grid_height * 0.5,
         generate.grid_width, generate.grid_height}, generate_matrix});
    output.push_back(std::move(item));
    ++update.scene_items_rebuilt;
  }
  // Unselected contours return with their source: in an overlay's original, or as their
  // own item when no output path came from that source.
  for (std::size_t index = 0; index < residual.size() && index < items.size(); ++index) {
    if (!residual[index] || (residual_merged[index] && !overlay)) continue;
    auto& source = items[index];
    if (overlay) {
      auto full = *source.path;
      append_contours(full, *residual[index]);
      source.path = std::make_shared<const CanonicalPath>(std::move(full));
      continue;
    }
    auto rest = source;
    rest.path = residual[index];
    rest.local_bounds = residual[index]->bounds;
    if (rest.role == DrawRole::stroke && rest.stroke) rest.local_bounds = padded(rest.local_bounds, rest.stroke->width * 0.5);
    rest.transformed_bounds = transformed_bounds(rest.local_bounds, rest.world_matrix);
    rest.visual_bounds = padded(rest.transformed_bounds, 1.0);
    output.push_back(std::move(rest));
  }
  // Path Outline and Extrude are live overlay objects. Their contributors stay
  // authoritative and paint after generated geometry. For Extrude this is the
  // actual front face, preserving the source Fill and Stroke unchanged.
  if (generate.kind == GenerateModifierKind::path_outline ||
      generate.kind == GenerateModifierKind::extrude) {
    select_draw_items(items, generate, "generated/original");
    output.insert(output.end(), std::make_move_iterator(items.begin()),
                  std::make_move_iterator(items.end()));
  }
  // Edge Highlight and a Bezier Handles showing its sources paint over them.
  if (generate.kind == GenerateModifierKind::edge_highlight || (bezier_handles && generate.bezier_handles.show_source))
    output.insert(output.begin(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
  return output;
}

}  // namespace vecto::core
