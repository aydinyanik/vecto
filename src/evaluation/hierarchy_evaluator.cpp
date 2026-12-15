#include "shader_graph_resolve.hpp"
#include "graph_image_sources.hpp"
#include "graph_image_program.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/selection_object.hpp"
#include "blend_range.hpp"
#include "hierarchy_root_publication.hpp"
#include "filter_layer_scope.hpp"
#include "scene_populations.hpp"
#include "instance_override_overlay.hpp"
#include "layer_3d_evaluation.hpp"
#include "layer_3d_occurrences.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "layer_3d_capture.hpp"
#include "vecto/core/video_time_map.hpp"
#include "material_transport_refresh.hpp"
#include "fluid_output.hpp"
#include "paint_layer_item.hpp"
#include "vecto/core/particle_output.hpp"
#include "generated_selection_evaluation.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/hypocycloid.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/maze_solution_space.hpp"
#include "vecto/core/recording_motion.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "cache_budgets.hpp"
#include "effector_field_evaluator.hpp"
#include "drawing_tween_evaluation.hpp"
#include "cloner_time_offset.hpp"
#include "generated_draw_order.hpp"
#include "character_draw_order_items.hpp"  // GAME-035
#include "clone_space_sources.hpp"
#include "deformer_field_evaluation.hpp"
#include "attachment_point_mapping.hpp"
#include "deformer_input.hpp"
#include "slice_extend_batch.hpp"
#include "deformer_text_clip.hpp"
#include "fit_curve_reference.hpp"
#include "curve_reference.hpp"
#include "../modifiers/inflate_prepared_cache.hpp"
#include "../modifiers/spline_deformer_map.hpp"
#include "../modifiers/fit_curve_map.hpp"
#include "../modifiers/deformer_field_parameters.hpp"
#include "../modifiers/rig_binding_map.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "raster_warp_item.hpp"
#include "deformer_publications.hpp"
#include "scan_image_evaluation.hpp"
#include "point_field_source.hpp"
#include "primitive_field_sampling.hpp"
#include "text_field_sampling.hpp"
#include "image_source_sampling.hpp"
#include "vecto/core/data_table_store.hpp"
#include "object_output_evaluation.hpp"
#include "transition_group_evaluation.hpp"
#include "pattern_evaluation.hpp"
#include "vecto/core/pattern_paint_wrap.hpp"
#include "vecto/core/paint_layer.hpp"
#include "halftone_cache.hpp"
#include "dependency_index.hpp"
#include "sampled_appearance_invalidation.hpp"
#include "parallel_walk.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/work_pool.hpp"
#include "draw_item_runs.hpp"
#include "scene_item_buffer_pool.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <numbers>
#include <unordered_set>
#include <utility>
namespace vecto::core {
#include "hierarchy_evaluator_cache.inc"

void RectangleEvaluator::fail_next_bend_auxiliary(std::string reason) {
  fail_next_bend_auxiliary_ = std::move(reason);
}


const DependencyIndex& RectangleEvaluator::dependencies(const Document& document) {
  if (!dependency_index_) dependency_index_ = std::make_shared<DependencyIndex>();
  dependency_index_->sync(document);
  return *dependency_index_;
}

namespace {
// The first warning wins; one dropped that is not deterministic still makes the slot's not.
void strand_nonfatal(std::optional<EvaluationWarning>& slot, EvaluationWarning value) {
  if (!slot) slot = std::move(value);
  else if (!value.deterministic) slot->deterministic = false;
}
// Fields and Effectors parented under a modifier configure it rather than feed it, so a
// modifier holding only them is still a leaf modifier of its parent.
bool without_inputs(const Document& document, const std::vector<Uuid>& children) {
  return std::ranges::all_of(children, [&](const Uuid& id) { return configures_modifier(document, id); });
}
// A Generate modifier that runs as a leaf modifier of its parent, not as a generator node.
const GenerateModifierIntent* leaf_generate(const Document& document, const Uuid& id) {
  using K = GenerateModifierKind;
  const auto* generate = document.find_generate_modifier(id);
  return generate && without_inputs(document, generate->children) && !is_growth_kind(generate->kind) &&
      std::ranges::none_of(std::array{K::particle_system, K::maze, K::maze_solution, K::point_loom, K::morph, K::trail,
          K::knife, K::cross_cut, K::cloner, K::image_trace, K::packing, K::circle_packing, K::halftone, K::speed_lines,
          K::puzzle, K::repeat, K::repeat_step, K::connect_nearest, K::bezier_handles}, [&](K kind) { return generate->kind == kind; }) ? generate : nullptr;
}
const GenerateModifierIntent* root_leaf_generate(const Document& document, const Uuid& id) {
  const auto* generate = document.find_generate_modifier(id);
  return leaf_generate(document, id) ? generate : generate && generate->kind == GenerateModifierKind::point_loom &&
      without_inputs(document, generate->children) ? generate : nullptr;
}
// A Repeat Step child: its leaf modifiers join the parent's chain on the iterations it runs.
const GenerateModifierIntent* repeat_step_of(const Document& document, const Uuid& id) {
  const auto* generate = document.find_generate_modifier(id);
  return generate && generate->kind == GenerateModifierKind::repeat_step ? generate : nullptr;
}
}  // namespace

bool RectangleEvaluator::rebuild_scene(const EvalContext& eval,
    const Document &document, std::optional<Uuid> active_artboard,
    EvaluationMetrics &update, std::optional<EvaluationWarning> &warning,
    std::optional<EvaluationWarning> &nonfatal_warning,
    std::optional<Rect> &dirty, const Uuid* capture_root,
     std::vector<DrawItem>* capture_output, EvaluatedScene* capture_scene, const Uuid* excluded,
     std::shared_ptr<const EvaluatedPointSource>* capture_points) {
  const EvalContextBinding bound(context_, eval);
  const bool document_reset = document_id_ != document.id().text();
  const bool revision_gap = !document_reset && document_revision_ != 0 &&
      document.mutation_revision() > document_revision_ + 1;
  // Skipped revisions are only a reason to discard caches when the document's
  // change log no longer says what they changed.
  const auto gap_changes = revision_gap ? document.changes_since(document_revision_) : std::nullopt;
  const bool skipped_revisions = revision_gap && !gap_changes;
  const bool change_affects_geometry = gap_changes ? gap_changes->affects_geometry
                                                   : document.last_change_affects_geometry();
  const bool structural = document_reset || structural_revision_ != document.structural_revision();
  if (document_reset || skipped_revisions) {
    subtree_cache_.clear();
    instance_overlays_.clear();
    root_modifier_cache_.clear();
    if (document_reset) { blend_last_valid_.clear(); perspective_last_valid_.clear(); }
  } else if (structural) {
    drop_removed_subtrees(document);
  }

  std::unordered_set<Uuid> affected;
#include "hierarchy_perspective_preflight.inc"
  NodeSet changed{pending_text_invalidations_.empty()
      ? std::span<const Uuid>{gap_changes ? gap_changes->nodes : document.last_changed_nodes()}
      : std::span<const Uuid>{pending_text_invalidations_}};
  if (gap_changes && !pending_text_invalidations_.empty())
    for (const auto& id : gap_changes->nodes) changed.insert(id);
  // Sampler effectors and Halftone generators sample processed appearance, so a
  // paint-only change is a geometry dependency for their consumers. While the
  // change log names every change, hierarchy order and the dependency index say
  // which ones it reaches; otherwise every one re-evaluates. Camera changes do
  // not enter here.
  const bool revision_changed = document.mutation_revision() != document_revision_;
  const bool samplers = std::ranges::any_of(document.effectors(),
      [](const auto& effector) { return effector.kind == EffectorKind::sampler; });
  bool resample_all{};
  if (revision_changed && (samplers || std::ranges::any_of(document.generate_modifiers(),
          [](const auto& generate) { return generate.kind == GenerateModifierKind::halftone; }))) {
    const auto revision_changes = gap_changes ? gap_changes : document.changes_since(document_revision_);
    resample_all = structural || !revision_changes || revision_changes->unattributed ||
        document.has_node_graphs() || appearance_reads_other_nodes(document);
  }
  if (resample_all) {
    for (const auto& effector : document.effectors())
      if (effector.kind == EffectorKind::sampler) changed.insert(effector.id);
  } else if (revision_changed && samplers) {
    add_reached_samplers(document, dependencies(document), changed);
  }
  if (!point_source_cache_ || document_reset) point_source_cache_ = make_point_source_cache();
  const auto mark_branch = [&](Uuid id) {
    std::optional<Uuid> cursor{id};
    while (cursor) {
      affected.insert(*cursor);
      cursor = document.parent_of(*cursor);
    }
  };
  // Consumers of a changed node re-evaluate their branch. Fields and point
  // sources join the changed set instead, as if they had been edited.
  NodeSet consumers = changed;
  if (resample_all)
    for (const auto& generate : document.generate_modifiers())
      if (generate.kind == GenerateModifierKind::halftone) {
        mark_branch(generate.id);
        consumers.insert(generate.id);
      }
  dependencies(document).propagate(document, consumers, [&](const Uuid& id) {
    if (document.find_field(id) || document.point_source(id)) changed.insert(id);
    else mark_branch(id);
  });
  // Per-copy rows (data-sources.md 9.7) follow their own subtree and Fields, not the Cloner above.
  if (document_reset || skipped_revisions || structural) {
    clone_member_cache_.clear();
  } else if (!changed.empty() && !clone_member_cache_.empty()) {
    const bool field_changed = std::ranges::any_of(changed, [&](const Uuid& id) { return document.find_field(id) != nullptr; });
    prune_clone_members(document, [&](const Uuid& id) { return changed.contains(id); }, field_changed);
  }
  const bool image_field_changed = std::ranges::any_of(changed, [&](const Uuid& id) {
    const auto* field = document.find_field(id);
    return field && (field->kind == FieldKind::image || field->kind == FieldKind::color_range || field->kind == FieldKind::optical_flow || field->kind == FieldKind::depth_ai);
  });
  // Width modifiers consume the authored stroke appearance. Re-evaluate their
  // branches instead of replacing the final, already-scaled paint in place.
  const auto item_changed = [&](const DrawItem& item) {
    return changed.contains(item.source.text().empty() ? item.owner : item.source) ||
        changed.contains(item.owner);
  };
  const bool stroke_width_paint_change = std::ranges::any_of(scene_.items.view(), [&](const DrawItem& item) {
    return item_changed(item) && std::ranges::any_of(item.modifiers, [&](const Uuid& id) {
          const auto* bend = document.find_bend(id);
          return bend && bend->enabled && bend->kind == DeformerKind::stroke_width;
        });
  });
  // A newly eligible fill must reach the deformer traversal before the flattened
  // paint refresh. Point-value changes retain the existing shared parameter mesh.
  const bool material_transport_changed = !change_affects_geometry &&
      std::ranges::any_of(scene_.items.view(), [&](const DrawItem& item) {
        return item_changed(item) && material_transport_membership_changed(document, item);
      });
  // Barcode members carry background/intrinsic colors. Rebind those appearances
  // through the member traversal, reusing the cached canonical paths.
  const bool barcode_paint_changed = !change_affects_geometry &&
      std::ranges::any_of(scene_.items.view(), [&](const DrawItem& item) {
        if (!item_changed(item)) {
          return false;
        }
        const auto* source = document.find_primitive(item.source.text().empty() ? item.owner : item.source);
        return source && source->kind == PrimitiveKind::barcode;
      });
  const bool paint_only = !barcode_paint_changed && !material_transport_changed && !image_field_changed && !stroke_width_paint_change && pending_text_invalidations_.empty() &&
                          !change_affects_geometry &&
      std::ranges::none_of(changed, [&](const auto& id) {
        const auto* effector = document.find_effector(id);
        if (effector && effector->kind == EffectorKind::sampler) return true;
        // An object whose graph draws an image keeps its graph's carrier only when it
        // re-evaluates; the post-pass would repaint it from its own appearance.
        if (graph_image_graph(document, id)) return true;
        // Speed Lines colors are evaluated per line; never repaint them from appearance.
        if (const auto* own = document.find_generate_modifier(id); own && own->kind == GenerateModifierKind::speed_lines) return true;
        // Path-generating modifier outputs are owned by the modifier, so the flattened
        // post-pass cannot map them back to this source (instancing keeps a source);
        // re-traverse instead, reusing cached generated geometry.
        using K = GenerateModifierKind;
        for (auto cursor = document.parent_of(id); cursor; cursor = document.parent_of(*cursor))
          if (const auto* generate = document.find_generate_modifier(*cursor); generate &&
              generate->kind != K::cloner && generate->kind != K::circle_packing && generate->kind != K::packing &&
              generate->kind != K::puzzle)
            return true;
        return false;
      });
  if (!paint_only) {
    for (const auto& id : changed) mark_branch(id);
  } else {
#include "hierarchy_paint_invalidation.inc"
  }
  EvaluatedScene next;
  next.perspective_planes = std::move(perspective_planes);
  next.generation = scene_.generation;
  next.document_generation = document.mutation_revision();
  next.quality = quality_;
  for (const auto& [id, output] : scene_.point_sources)
    if (!document_reset && !skipped_revisions && !affected.contains(id) && document.point_source(id))
      next.point_sources.emplace(id, output);
  carry_deformer_publications(scene_, next, [&](const Uuid& id) {
    return !structural && !document_reset && !skipped_revisions && !affected.contains(id) && document.find_bend(id);
  });
  next.full_redraw = structural;
  std::unordered_map<Uuid, std::size_t> next_item_indices;
  std::unordered_map<Uuid, std::size_t> next_artboard_indices;
  next.artboards.reserve(document.artboards().size());
  if (!capture_root) {
    if (!scene_item_buffers_) scene_item_buffers_ = std::make_shared<SceneItemBufferPool>();
    next.items = scene_item_buffers_->acquire(std::max(structural ? std::size_t{} : scene_.items.size(),
                      document.texts().size() +
                      document.booleans().size() +
                      document.blends().size() * 4 +
                      document.generate_modifiers().size() * 2 +
                      document.primitives().size() + document.paths().size()));
  }

  auto set_nonfatal = [&](EvaluationWarning value) { strand_nonfatal(nonfatal_warning, std::move(value)); };

  // Each board's Material Output Size and preview texture size (MAT-013), found in one pass
  // over the primitives.
  struct BoardMaterial final {
    Uuid board, material;
    std::uint32_t output_size{};
    std::uint32_t preview_size{};
  };
  std::vector<BoardMaterial> material_output_sizes;
  for (const auto& primitive : document.primitives())
    if (primitive.kind == PrimitiveKind::material)
      if (const auto* board = document.owning_artboard(primitive.id))
        material_output_sizes.push_back(
            {board->id, primitive.id, primitive.material_output_size,
             material_preview_texture_size(primitive.material_output_size, primitive.material_preview_size)});
  for (const auto &artboard : document.artboards()) {
    if ((composition_root_ && artboard.id != *composition_root_) || (output_artboard_ && artboard.id != *output_artboard_) ||
        (!canvas_isolation_.active() && workspace_artboard_ && artboard.id != *workspace_artboard_)) continue;
    if (capture_root && document.owning_artboard(*capture_root) != &artboard) continue;
    EvaluatedArtboard evaluated;
    evaluated.id = artboard.id;
    evaluated.name = artboard.name;
    evaluated.width = artboard.width;
    evaluated.height = artboard.height;
    evaluated.transform = artboard.transform;
    evaluated.color = artboard_background(artboard);
    evaluated.seamless = artboard.seamless;
    for (const auto& material : material_output_sizes)
      if (material.board == artboard.id) {
        evaluated.material_output_size = material.output_size;
        evaluated.material_preview_size = material.preview_size;
        evaluated.material = material.material;
      }
    evaluated.world_quad = evaluated_artboard_quad(artboard);
    evaluated.world_bounds = transformed_bounds(
        {0.0, 0.0, artboard.width, artboard.height}, artboard.transform);
    evaluated.active = active_artboard && artboard.id == *active_artboard;
    if (!finite_rect(evaluated.world_bounds) ||
        evaluated.world_bounds.empty()) {
      warning = EvaluationWarning{
          artboard.id, "derived artboard geometry is non-finite or overflowed",
          true};
      return false;
    }
    next.artboard_bounds = united(next.artboard_bounds, evaluated.world_bounds);
    next_artboard_indices[evaluated.id] = next.artboards.size();
    next.artboards.push_back(std::move(evaluated));

    const auto append_bend_mapping = [&](
        std::vector<ManipulationProxy>& proxies, const BendIntent& bend,
        AffineTransform bend_matrix) {
      const auto mapping = evaluated_modifier_mapping(document, bend, bend_matrix);
      for (auto& proxy : proxies)
        if (std::ranges::find(proxy.modifier_mappings, mapping) ==
            proxy.modifier_mappings.end())
          proxy.modifier_mappings.push_back(mapping);
    };

    GeometryReferenceResolver resolve_deformed_geometry;
    bool dimension_reference{};
    auto apply_bend =
        [&](const BendIntent &bend, AffineTransform bend_matrix,
            std::vector<DrawItem> incoming) -> std::vector<DrawItem> {
      return restricted_deformer_input(document, bend.id, std::move(incoming), [&](std::vector<DrawItem> items) -> std::vector<DrawItem> {
      const auto modifier_mapping = evaluated_modifier_mapping(document, bend, bend_matrix);
      // A Rig Binding warps images and paint cels; other deformers need vectors.
      if (bend.enabled && !modifier_mapping.projective && !deformer_warps_rasters(bend.kind) &&
          std::ranges::any_of(items, [](const auto& item) { return !item.image_key.empty(); })) {
        set_nonfatal({bend.id, "Deformer requires vector geometry; linked images pass through", false});
        return items;
      }
      ++update.flattened_rows;
      Rect scope{0.0, 0.0, bend.width, bend.height};
      for (auto &item : items) {
        item.modifiers.push_back(bend.id);
        item.modifier_mappings.push_back(modifier_mapping);
      }
      if (items.empty()) {
        if (bend.enabled && bend.kind != DeformerKind::grid_snap)
          set_nonfatal({bend.id,
                        std::string(deformer_kind_name(bend.kind)) +
                            " has no eligible geometry",
                        false});
        return items;
      }
      if (!bend.enabled || std::ranges::find(rest_bindings_, bend.id) != rest_bindings_.end() ||
          (rig_setup_ && bend.kind == DeformerKind::rig_binding) ||
          (bend.kind!=DeformerKind::slice_extend &&
          bend.field_assignments.empty() && deformer_is_identity(bend)))
        return items;
      const auto bend_inverse = inverse(bend_matrix);
      if (!bend_inverse) {
        warning = EvaluationWarning{bend.id,
                                    "Bend transform cannot be inverted", true};
        return {};
      }
      const auto deformation_fields = field_layers_for_target(bend.field_assignments, kModifierFieldInfluence);
      const auto field_sampler = prepare_field_stack_sampler(
          eval_context(), document, *bend_inverse, bend.field_assignments);
      if (!bend.field_assignments.empty() && !field_sampler) {
        set_nonfatal({bend.id,
                      "Modifier Field stack could not be prepared; input is "
                      "passed through",
                      false});
        return items;
      }
#include "hierarchy_stroke_width.inc"
      const AffineTransform view_transform{view_scale_, 0.0, 0.0,
                                           view_scale_, 0.0, 0.0};
      BendEvaluationContext context{
          quality_, compose(view_transform, bend_matrix), bend_matrix};
      context.projective = modifier_mapping.projective;
      if (bend.kind == DeformerKind::fit_curve) {
        if (!fit_curve_cache_) fit_curve_cache_ = std::make_shared<FitCurveCache>();
        context.fit_curve_cache = fit_curve_cache_.get();
        if (deformer_targets_geometry(bend.targets)) for (auto& item : items)
          if (const auto error = prepare_deformer_text_clip(item,"Fit to Curve")) {
            set_nonfatal({bend.id,*error,false}); return items;
          }
      }
      if (bend.kind == DeformerKind::inflate) {
        if (!inflate_prepared_cache_)
          inflate_prepared_cache_ = std::make_shared<InflatePreparedCache>();
        context.inflate_prepared_cache = inflate_prepared_cache_.get();
      }
#include "hierarchy_deformer_references.inc"
      // A weighted Rig Binding refreshes it per item: each part has its own weights.
      auto reference_fingerprint = bend_reference_fingerprint(context);
      const auto cache_bend_output =
          [&](const ContentFingerprint &key,
              const std::shared_ptr<const CanonicalPath> &input,
              std::shared_ptr<const CanonicalPath> output) {
            const auto bytes = output ? canonical_path_bytes(*output) : 0;
            // Projective planes are not capped per source path.
            bend_cache_.insert_bounded(key, bend.id.text(), bend_cache_group(bend, input), bytes,
                BendCacheEntry{input, std::move(output), reference_fingerprint},
                context.projective ? kBendCacheEntries : kCacheEntriesPerOwner,
                kBendCacheEntries, kBendCacheBytes);
          };
#include "hierarchy_deformer_material_mapping.inc"
        const Rect raster_rest = item.local_bounds;
        std::shared_ptr<const CanonicalPath> output;
        std::shared_ptr<const TextPaintPlan> fallback_paint_plan;
        std::shared_ptr<const CanonicalPath> fallback_clip_path;
        std::vector<EvaluatedAppearanceLayer> fallback_appearance_layers;
        bool store_last_valid = false;
        bool point_mapping_passthrough = false;
        bool stale_from_current_bend = false;
        bool auxiliary_numerical_failure = false;
        bool fit_auxiliary_failure = false;
        const auto previous = bend_last_valid_.find(fallback_key);
        const auto* cached = bend_cacheable ? bend_cache_.find(key) : nullptr;
        if (cached && cached->reference_fingerprint == reference_fingerprint) {
          output = cached->output;
          ++update.bend_cache_hits;
        } else {
          const auto transformed =
              transform_canonical_path(item.path, relative);
          const auto result =
              evaluate_bend_path(transformed, bend, scope, context);
          output = result.path;
          point_mapping_passthrough = result.passthrough;
          ++update.bend_evaluations;
          ++update.bend_cache_misses;
          update.bend_subdivided_segments += result.subdivided_segments;
          if (result.warning) {
            if (fit_input) {
              set_nonfatal({bend.id,*result.warning,false}); item=std::move(*fit_input); continue;
            }
            if (context.projective) if (const auto grid = perspective_ancestor(document, bend.id, PerspectiveRole::grid)) invalid_perspective_grids.insert(*grid);
            const bool numerical =
                result.warning->find("numerical") != std::string::npos;
            if (numerical && previous != bend_last_valid_.end()) {
              output = previous->second.path;
              fallback_paint_plan = previous->second.text_paint_plan;
              fallback_clip_path = previous->second.clip_path;
              fallback_appearance_layers = previous->second.appearance_layers;
              // Inflate diagnostics must not change authored color/opacity.
              // The warning still identifies a retained last-valid result.
              item.stale |= bend.kind != DeformerKind::inflate;
              stale_from_current_bend = true;
              set_nonfatal({bend.id, *result.warning, true});
            } else {
              // Without a retained result the input passes through: it follows from the inputs
              // unless a numerical failure would retain a later result.
              set_nonfatal({bend.id, *result.warning, false, !numerical});
              store_last_valid = !numerical;
            }
          } else {
            store_last_valid = true;
            if (bend.field_assignments.empty())
              cache_bend_output(key, item.path, output);
          }
        }
        const auto deform_auxiliary =
            [&](const std::shared_ptr<const CanonicalPath> &path,
                AffineTransform auxiliary_relative)
             -> std::shared_ptr<const CanonicalPath> {
          const auto auxiliary_key = bend_cacheable
              ? bend_cache_key(bend, path, auxiliary_relative, scope, quality_,
                               context.projective ? 0 : reference_fingerprint, bend_matrix)
              : ContentFingerprint{};
          const auto* cached_auxiliary = bend_cacheable ? bend_cache_.find(auxiliary_key) : nullptr;
          if (cached_auxiliary && cached_auxiliary->reference_fingerprint == reference_fingerprint) {
            ++update.bend_cache_hits;
            return cached_auxiliary->output;
          }
          const auto transformed =
              transform_canonical_path(path, auxiliary_relative);
          auto result = evaluate_bend_path(transformed, bend, scope, context);
          if (fail_next_bend_auxiliary_) {
            result.path = transformed;
            result.warning =
                std::exchange(fail_next_bend_auxiliary_, std::nullopt);
            if (result.warning->find("numerical") == std::string::npos)
              *result.warning += " numerical auxiliary failure";
            result.passthrough = true;
            result.subdivided_segments = 0;
          }
          ++update.bend_evaluations;
          ++update.bend_cache_misses;
          update.bend_subdivided_segments += result.subdivided_segments;
          if (result.warning) {
            if (context.projective) if (const auto grid = perspective_ancestor(document, bend.id, PerspectiveRole::grid)) invalid_perspective_grids.insert(*grid);
            const bool numerical =
                result.warning->find("numerical") != std::string::npos;
            auxiliary_numerical_failure |= numerical;
            fit_auxiliary_failure |= fit_input.has_value();
            set_nonfatal({bend.id, *result.warning,
                          numerical && previous != bend_last_valid_.end(), !numerical});
            return result.path;
          }
          if (bend.field_assignments.empty())
            cache_bend_output(auxiliary_key, path, result.path);
          return result.path;
        };
        std::shared_ptr<const TextPaintPlan> output_paint_plan;
        if (!stale_from_current_bend && input_paint_plan) {
          auto plan = std::make_shared<TextPaintPlan>(*input_paint_plan);
          bool valid = true;
          for (auto &batch : plan->batches) {
            if (!batch.path)
              continue;
            batch.path = batch.path == input_path
                             ? output
                             : deform_auxiliary(batch.path, relative);
            if (!batch.path) {
              valid = false;
              break;
            }
          }
          if (valid)
            output_paint_plan = std::move(plan);
        } else if (stale_from_current_bend)
          output_paint_plan = fallback_paint_plan;
        std::shared_ptr<const CanonicalPath> output_clip_path;
        if (!stale_from_current_bend && input_clip_path) {
          output_clip_path = deform_auxiliary(input_clip_path, relative);
        } else if (stale_from_current_bend)
          output_clip_path = fallback_clip_path;
        std::vector<EvaluatedAppearanceLayer> output_appearance_layers;
        if (!stale_from_current_bend) {
          output_appearance_layers.reserve(input_appearance_layers.size());
          for (const auto &layer : input_appearance_layers) {
            if (!layer.path)
              continue;
            auto deformed = deform_auxiliary(
                layer.path, compose(relative, layer.replay_transform));
            if (!deformed)
              continue;
            auto output_layer = layer;
            output_layer.path = std::move(deformed);
            output_layer.replay_transform = {};
            output_layer.geometry_fingerprint = path_fingerprint(*output_layer.path).low;
            const auto layer_relative =
                compose(relative, layer.replay_transform);
            transport_entry(output_layer,
                            layer.path ? layer.path->bounds : item.local_bounds,
                            layer_relative, std::nullopt);
            output_appearance_layers.push_back(std::move(output_layer));
          }
        } else {
          output_appearance_layers = std::move(fallback_appearance_layers);
        }
        if (fit_auxiliary_failure) { item=std::move(*fit_input); continue; }
        if (auxiliary_numerical_failure) {
          store_last_valid = false;
          if (previous != bend_last_valid_.end()) {
            output = previous->second.path;
            output_paint_plan = previous->second.text_paint_plan;
            output_clip_path = previous->second.clip_path;
            output_appearance_layers = previous->second.appearance_layers;
            item.stale |= bend.kind != DeformerKind::inflate;
            stale_from_current_bend = true;
          }
        }
        if (store_last_valid) {
          bend_last_valid_[fallback_key] = {output, output_paint_plan,
                                            output_clip_path,
                                            output_appearance_layers};
        }
        if (item.source.text().empty())
          item.source = item.owner;
        if (!point_mapping_passthrough && !stale_from_current_bend)
          item.modifier_mappings.back().attachment_points = attachment_point_map(
              document, bend, scope, context, item, bend_matrix);
#include "hierarchy_perspective_stroke.inc"
        item.path = std::move(output);
        // A geometry deformer has materialized each Blend member into the
        // deformer frame. The retained continuous-sweep inputs still describe
        // the undeformed Blend and must not be submitted by the renderer.
        item.continuous_blend_owner.reset();
        item.continuous_blend_path.reset();
        item.world_matrix = bend_matrix;
        item.transform = decompose(bend_matrix).value_or(TransformIntent{});
        item.local_bounds = item.path ? item.path->bounds : Rect{};
        if (item.role == DrawRole::stroke && item.stroke)
          item.local_bounds =
              padded(item.local_bounds, item.stroke->width * 0.5);
        item.local_clip.reset();
        item.local_clip_path = std::move(output_clip_path);
#include "hierarchy_shape_clip_deformation.inc"
        item.text_paint_plan = std::move(output_paint_plan);
        item.appearance_layers = std::move(output_appearance_layers);
        if (deformer_warps_rasters(bend.kind) &&
            !warp_raster_item(item, raster_rest, relative,
                              [&](Point p) { return map_deformer_point(p, bend, scope, context).point; },
                              quality_, context.host_to_view,
                              !context.field_value && !context.parameter_value && !context.influence, rig_mesh_depth(context), rig_mesh_off_mesh(context)))
          set_nonfatal({bend.id, std::string(deformer_kind_name(bend.kind)) + " could not warp the raster artwork", false});
        item.transformed_bounds =
            transformed_bounds(item.local_bounds, bend_matrix);
        update_appearance_visual_bounds(item);
        if (!slice_batch.shifts.empty()) apply_slice_extend_push(item, slice_batch.shifts[&item-items.data()], bend_matrix);
        ++update.scene_items_rebuilt;
      }
      if (material_target && !eligible_material_found && !geometry_target)
        set_nonfatal({bend.id,
                      "Material target has no eligible object-bounds "
                      "coordinate-based fill",
                      false});
      if (material_frame_failure)
        set_nonfatal({bend.id,
                      "Material coordinate frame could not be preserved; "
                      "mapping is passed through",
                      false});
      if (material_failure)
        set_nonfatal({bend.id,
                      "Material parameter mesh exceeded its deterministic "
                      "quality budget; mapping is passed through",
                      false});
      while (bend_last_valid_.size() > 4096)
        bend_last_valid_.erase(bend_last_valid_.begin());
      return items;
      });
    };

#include "hierarchy_blend_evaluation.inc"

    const GeometryReferenceResolver resolve_dimension_geometry = [&](const Uuid& source) {
      return capture_dimension_geometry(document, artboard, source, resolve_deformed_geometry, apply_bend);
    };

    // The serial walk's strand; parallel tasks have their own (parallel_walk.hpp).
    BranchWarningScope* branch_warning_scope{};
    std::unordered_set<Uuid> resolving_points, resolving_geometry;
    bool reference_deformers{};
    WalkState root_state{update, warning, nonfatal_warning, resolving_points, resolving_geometry,
                         reference_deformers, branch_warning_scope};
    ParallelResults parallel_results;  // units evaluated ahead of the walk (parallel_walk.hpp)
#include "hierarchy_node_evaluation.inc"
#include "reference_appearance_capture.inc"

    if (capture_root) {
      const auto world = document.world_matrix(*capture_root);
      if (!world || !capture_output) return false;
      auto branch = evaluate_node(*capture_root, *world, {}, true, false, eval_context().geometry_captures != nullptr, true);
      // A Time Offset lane and kept-warning captures (3D particle Shape sources) show their
      // sources as the current frame does, warnings included.
      if (warning || (nonfatal_warning && !time_offset_capture_ && !capture_keeps_nonfatal_)) return false;
      if (capture_points) {
        const auto found = next.point_sources.find(*capture_root);
        *capture_points = found == next.point_sources.end() ? nullptr : found->second;
      }
      if (capture_scene) capture_scene->occurrences = branch.occurrences;
      *capture_output = std::move(branch.items).take();
      expand_particle_batches(*capture_output);
      return true;
    }

    if (artboard.visibility != Visibility::off || canvas_isolation_.active()) {
      const auto isolated_roots = canvas_isolation_.roots_for_artboard(document, artboard.id);
      const auto& roots = canvas_isolation_.active() ? isolated_roots : artboard.children;
      const auto board_matrix = affine_from(artboard.transform);
      std::vector<DrawItem> root_items;
      // Assemble into the reserved publication buffer instead of discarding it
      // after repeatedly growing a separate root population.
      if (next.items.empty()) root_items.swap(next.items.edit());
      struct RootModifier final {
        const BendIntent *bend{};
        const GenerateModifierIntent *generate{};
      };
      std::vector<RootModifier> root_modifiers;
      bool outline_consumes_hidden = false;
      if (!canvas_isolation_.active()) for (const auto &child : roots) {
        if (const auto *bend = document.find_bend(child);
            bend && without_inputs(document, bend->children)) {
          if (bend->visibility != Visibility::off)
            root_modifiers.push_back({bend, nullptr});
          continue;
        }
        // Root leaf modifiers; a childless Point Loom also acts on the root.
        if (const auto *generate = root_leaf_generate(document, child)) {
          if (generate->visibility != Visibility::off) {
            root_modifiers.push_back({nullptr, generate});
            outline_consumes_hidden = outline_consumes_hidden ||
                (generate->enabled &&
                  (generate->kind == GenerateModifierKind::path_outline ||
                   generate->kind == GenerateModifierKind::edge_highlight));
          }
        }
      }
      // Quality invalidation drops subtree caches; graph populations are already known.
      std::size_t graph_item_capacity{};
      for (const auto& child : roots) {
        const auto graph = graph_evaluation_.geometry.find(child.text());
        if (graph != graph_evaluation_.geometry.end() && graph->second && document.enabled_of(child) == true &&
            (outline_consumes_hidden || document.visibility_of(child) != Visibility::off))
          graph_item_capacity += graph->second->members.size();
      }
      root_items.reserve(graph_item_capacity);
      // Independent subtrees with enough uncached work evaluate as parallel tasks first (parallel_walk.hpp).
      parallel_results.clear();
      if (!canvas_isolation_.active() && root_modifiers.empty() && !outline_consumes_hidden && !capture_root && !excluded && !fail_next_ &&
          !fail_next_boolean_ && !fail_next_bend_auxiliary_ && !PlaybackCache::on_worker() && WorkPool::shared().lanes() > 1)
        parallel_results = run_parallel_units(parallel_units(document, artboard, board_matrix,
            [&](const Uuid& id) { return affected.contains(id) || !subtree_cache_.contains(id); }, graph_evaluation_,
            WorkPool::shared().lanes()),
            [&](WalkState& strand, const ParallelUnit& unit) {
              return evaluate_node_impl(strand, unit.node, unit.parent_matrix, std::nullopt, false, true, false,
                                        unit.paint_visible, nullptr);
            },
            [&](ParallelWalkWrites& writes) { replay_parallel_writes(writes); }, update.parallel_tasks);
      std::vector<std::pair<Uuid, std::uint64_t>> root_inputs;
      for (const auto &child : roots) {
        const auto *bend = document.find_bend(child);
        if (!canvas_isolation_.active() && ((bend && without_inputs(document, bend->children)) ||
            root_leaf_generate(document, child))) {
          append_empty_parent_proxy(next.manipulation_proxies, child, child,
              compose(board_matrix, attachment_local_matrix(document, child)),
              document.visibility_of(child) != Visibility::off);
          continue;
        }
        const auto root_size = root_items.size();
        const auto matrix = canvas_isolation_.active() ? document.world_matrix(child).value_or(board_matrix) : board_matrix;
        bool allow_cache = !outline_consumes_hidden;
        // An overlapping root also occurs with a parent-relative cache inside its selected ancestor.
        if (canvas_isolation_.active())
          for (auto parent = document.parent_of(child); parent; parent = document.parent_of(*parent))
            if (std::ranges::find(roots, *parent) != roots.end()) { allow_cache = false; break; }
        auto parallel = take_parallel(root_state, parallel_results, child, matrix);
        auto branch = parallel ? std::move(*parallel) : evaluate_node(child, matrix, std::nullopt, canvas_isolation_.active(),
            allow_cache, outline_consumes_hidden, true, canvas_isolation_.active() ? nullptr : &root_items);
        if (warning)
          return false;
        root_inputs.emplace_back(child, publish_root_branch(canvas_isolation_, document, child,
            std::move(branch), next, root_items, root_size));
      }
      std::vector<Uuid> modifier_ids;
      for (const auto& modifier : root_modifiers)
        modifier_ids.push_back(modifier.bend ? modifier.bend->id : modifier.generate->id);
      const auto edited = [&](const Uuid& id) { return affected.contains(id) || changed.contains(id); };
      const bool root_cacheable = !root_modifiers.empty() && !capture_root && !excluded &&
          std::ranges::none_of(modifier_ids, edited) &&
          std::ranges::none_of(root_inputs, [&](const auto& input) {
            return input.second == 0 || (input.second != kEmptyBranch && edited(input.first));
          });
      const auto root_cached = root_cacheable ? root_modifier_cache_.find(artboard.id) : root_modifier_cache_.end();
      const auto warning_before = nonfatal_warning;
      const bool root_hit = root_cached != root_modifier_cache_.end() &&
          same_warning(root_cached->second.warning_before, warning_before) &&
          root_cached->second.document == document.id().text() && root_cached->second.inputs == root_inputs &&
          root_cached->second.modifiers == modifier_ids && root_cached->second.board == board_matrix &&
          root_cached->second.quality == quality_ && root_cached->second.view_scale == view_scale_ &&
          root_cached->second.outline_consumes_hidden == outline_consumes_hidden;
      if (root_hit) {
        root_items = root_cached->second.output;
        nonfatal_warning = root_cached->second.warning_after;
      } else if (!root_modifiers.empty()) expand_particle_batches(root_items);
      for (const auto &modifier : root_modifiers) {
        if (modifier.bend) {
          const auto bend_matrix =
              compose(board_matrix, affine_from(modifier.bend->transform));
          append_bend_mapping(next.manipulation_proxies, *modifier.bend,
                              bend_matrix);
          if (!root_hit) root_items = apply_bend(
              *modifier.bend, bend_matrix, std::move(root_items));
        } else if (!root_hit) {
          root_items = ordered_generate_output(*modifier.generate, apply_generate(
              document, *modifier.generate, artboard, modifier.generate->id,
              compose(board_matrix, affine_from(modifier.generate->transform)),
              std::move(root_items), update, warning, nonfatal_warning, true));
        }
        if (warning)
          return false;
      }
      // A hit repeats the warning the modifiers left, for the same incoming warning. Output that
      // left a warning that is not deterministic is never reused.
      const bool reusable_warning = same_warning(warning_before, nonfatal_warning) ||
          (nonfatal_warning && nonfatal_warning->deterministic);
      if (!root_hit && root_cacheable && reusable_warning)
        root_modifier_cache_[artboard.id] = {document.id().text(), std::move(root_inputs), std::move(modifier_ids),
            board_matrix, quality_, view_scale_, outline_consumes_hidden, warning_before, nonfatal_warning, root_items};
      else if (!root_hit && !capture_root && !excluded)
        root_modifier_cache_.erase(artboard.id);
      publish_root_items(next, std::move(root_items));
    }
  }

#include "hierarchy_paint_refresh.inc"
  apply_clone_poses(document,next.items.edit());
  for (auto &item : next.items)
    prepare_path_length_materials(item, update, nonfatal_warning);
  bind_sdf_material_sources(document, next, &nonfatal_warning);
  bind_path_blur_sources(eval_context(), document, next, &nonfatal_warning);
  {
    // Lens Flare population lights read the members this pass published (LF-4a).
    std::optional<ScenePopulations> populations;
    std::optional<EvalContext> populated;
    std::optional<EvalContextBinding> population_binding;
    if (document_reads_populations(document)) {
      populations.emplace(document, next, physics_particles_);
      populated.emplace(eval_context());
      populated->population = [&populations](const Uuid& object) { return populations->find(object); };
      population_binding.emplace(context_, *populated);
    }
    auto* field_maps = bind_scene_effect_fields(document, next, capture_root || capture_scene || excluded);
    build_filter_layer_scopes(eval_context(), document, next, nonfatal_warning, &scene_, field_maps);
  }
  bind_pattern_materials(next);
  bind_mask_sources(document, next, nonfatal_warning);
  if (!next.artboards.empty()) {
    const auto &first = next.artboards.front();
    next.artboard_width = first.width;
    next.artboard_height = first.height;
    next.artboard_transform = first.transform;
    next.artboard_color = first.color;
  }
  for (std::size_t index = 0; index < next.items.size(); ++index) {
    const auto &item = next.items[index];
    next_item_indices.try_emplace(item.owner, index);
    if (!item.source.empty())
      next_item_indices.try_emplace(item.source, index);
  }

#include "hierarchy_scene_redraw.inc"
  if (halftone_cache_) halftone_cache_->recycle(scene_.items);
  scene_ = std::move(next);
  item_indices_ = std::move(next_item_indices);
  artboard_indices_ = std::move(next_artboard_indices);
  active_artboard_index_.reset();
  if (active_artboard) {
    const auto active = artboard_indices_.find(*active_artboard);
    if (active != artboard_indices_.end())
      active_artboard_index_ = active->second;
  }
  return true;
}

} // namespace vecto::core
