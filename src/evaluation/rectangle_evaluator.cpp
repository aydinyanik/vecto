#include "vecto/core/evaluator.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "../geometry/barcode_runtime.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "dependency_index.hpp"
#include "graph_image_program.hpp"
#include "layer_3d_evaluation.hpp"
#include "material_transport_refresh.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "object_output_evaluation.hpp"
#include "sampled_appearance_invalidation.hpp"
#include "scene_item_spare.hpp"
#include "vecto/core/eval_context.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {

void record_effect_resolution(const DrawItem& item, EvaluationMetrics& update) noexcept {
  for (const auto& style : item.style_program) {
    update.effect_resolutions += style.effects.size();
    update.effect_bounds_evaluations += std::ranges::count_if(
        style.effects, [](const EvaluatedEffect& effect) { return effect.enabled; });
  }
}

void record_shadow_reuse(const DrawItem& before, const DrawItem& after,
                         EvaluationMetrics& update) noexcept {
  for (const auto& style : after.style_program) for (const auto& effect : style.effects) {
    if (effect.type != EffectType::drop_shadow &&
        effect.type != EffectType::inner_shadow &&
        effect.type != EffectType::outer_glow &&
        effect.type != EffectType::inner_glow) continue;
    for (const auto& old_style : before.style_program) {
      const auto old = std::ranges::find(old_style.effects, effect.effect,
                                         &EvaluatedEffect::effect);
      if (old == old_style.effects.end()) continue;
      if (old->blur_radius == effect.blur_radius &&
          old->spread_radius == effect.spread_radius &&
          old->shadow_offset == effect.shadow_offset &&
          (old->shadow_color != effect.shadow_color ||
           old->shadow_opacity != effect.shadow_opacity))
        ++update.shadow_blur_reuses;
    }
  }
}

bool same_geometry(const DrawItem& left, const DrawItem& right) noexcept {
  return left.path == right.path && left.artboard_owner == right.artboard_owner &&
          left.world_matrix == right.world_matrix &&
         left.local_bounds == right.local_bounds &&
         left.transformed_bounds == right.transformed_bounds;
}


// The canvas/output target and every overridden branch's precision, read by renderers.
void publish_compositing_precision(EvaluatedScene& scene, const Document& document) {
  scene.compositing_precision = document.color.compositing_precision();
  auto overrides = document.precision_overrides();
  scene.object_precision = overrides.empty() ? nullptr
      : std::make_shared<const std::unordered_map<Uuid, CompositingPrecision>>(std::move(overrides));
}
}  // namespace


Point CanvasProjection::world_to_view(Point world) const noexcept {
  return orientation.to_screen({offset.x + world.x * scale, offset.y + world.y * scale});
}

Point CanvasProjection::view_to_world(Point view) const noexcept {
  const auto unrotated = orientation.from_screen(view);
  return {(unrotated.x - offset.x) / scale, (unrotated.y - offset.y) / scale};
}

Point CanvasProjection::view_delta_to_world(Point view_delta) const noexcept {
  const auto unrotated = orientation.vector_from_screen(view_delta);
  return {unrotated.x / scale, unrotated.y / scale};
}

Point CanvasProjection::world_delta_to_view(Point world_delta) const noexcept {
  return orientation.vector_to_screen({world_delta.x * scale, world_delta.y * scale});
}

AffineTransform CanvasProjection::world_to_view_transform() const noexcept {
  const auto x_axis = world_delta_to_view({1.0, 0.0});
  const auto y_axis = world_delta_to_view({0.0, 1.0});
  const auto origin = world_to_view({0.0, 0.0});
  return {x_axis.x, x_axis.y, y_axis.x, y_axis.y, origin.x, origin.y};
}

AffineTransform CanvasProjection::view_to_world_transform() const noexcept {
  const auto x_axis = view_delta_to_world({1.0, 0.0});
  const auto y_axis = view_delta_to_world({0.0, 1.0});
  const auto origin = view_to_world({0.0, 0.0});
  return {x_axis.x, x_axis.y, y_axis.x, y_axis.y, origin.x, origin.y};
}

CanvasProjection CanvasProjection::unrotated() const noexcept {
  auto plain = *this;
  plain.orientation = {};
  return plain;
}

Point CanvasProjection::world_to_physical(Point world) const noexcept {
  const auto view = world_to_view(world);
  return {view.x * device_scale, view.y * device_scale};
}

CanvasProjection make_canvas_projection(Rect world_bounds, double logical_width,
                                        double logical_height, double device_scale,
                                        CanvasCamera camera, bool snap_offset) noexcept {
  constexpr double margin = 40.0;
  const double fit_width = camera.fit_width > 0.0 ? camera.fit_width : logical_width;
  const double fit_height = camera.fit_height > 0.0 ? camera.fit_height : logical_height;
  const double fitted = world_bounds.empty() ? 1.0 :
      std::min(std::max(1.0, fit_width - margin * 2.0) / world_bounds.width,
               std::max(1.0, fit_height - margin * 2.0) / world_bounds.height);
  const double scale = std::max(1.0e-9, fitted * std::clamp(camera.zoom, 0.05, 64.0));
  const double physical = std::max(1.0e-9, device_scale);
  // Whole device pixels: retained tiles then blit 1:1 at every pan offset.
  const auto snap = [physical, snap_offset](double offset) {
    return snap_offset ? std::round(offset * physical) / physical : offset;
  };
  return {scale,
          {snap((logical_width - world_bounds.width * scale) * 0.5 - world_bounds.x * scale +
                camera.pan.x),
           snap((logical_height - world_bounds.height * scale) * 0.5 - world_bounds.y * scale +
                camera.pan.y)},
          physical};
}

const EvalContext& RectangleEvaluator::eval_context() const noexcept {
  // Outside an evaluation: no frame, history, audio, drawings or Point Field resolver.
  static const EvalContext none;
  return context_ ? *context_ : none;
}

EvaluationResult RectangleEvaluator::evaluate(const Document& document,
                                               std::optional<Uuid> active_artboard, const EvalContext* outer) {
  // An unchanged revision returns the published scene below; resolving
  // bindings or swatch links would copy the whole document for nothing.
  const bool unchanged = pending_text_invalidations_.empty() && !fail_next_ &&
      document_id_ == document.id().text() && document_revision_ == document.mutation_revision();
  std::shared_ptr<BarcodeRuntime> active_barcode_runtime;
  if (!unchanged || !retain_barcode_runtime_) {
    const bool has_barcode = std::ranges::any_of(document.primitives(), [](const auto& primitive) {
      return primitive.kind == PrimitiveKind::barcode;
    });
    if (!has_barcode) {
      barcode_runtime_.reset();
    } else if (!barcode_runtime_) {
      try {
        active_barcode_runtime = BarcodeRuntime::acquire();
        if (retain_barcode_runtime_) {
          barcode_runtime_ = active_barcode_runtime;
        }
      } catch (const std::exception&) {
        // Each affected object reports the actionable loader diagnostic below.
      }
    }
  }
  if (!unchanged && (has_path_point_bindings(document) || has_unresolved_swatch_links(document))) {
    auto resolved = document;
    if (has_unresolved_swatch_links(resolved)) resolve_swatch_links(resolved);
    apply_path_point_bindings(resolved);
    return evaluate(resolved, active_artboard, outer);
  }
  // Called by evaluate_frame, the frame's context; in a nested evaluation, the outer one. Otherwise
  // this document at frame 0, untimed beyond Time Fields, with discarded diagnostics.
  EvalDiagnostics diagnostics;
  EvalContext eval;
  if (frame_context_) eval = *frame_context_;
  else if (outer) {
    eval = *outer;
    // The outer frame's motion describes its own document, not a historical copy.
    if (outer->sampled != &document) { eval.motion = {}; eval.motion_pose = {}; }
  }
  else {
    eval.authored = &document; eval.sampled = &document;
    eval.audio = [this](const auto& source) { return sound_audio(source); };
    eval.diagnostics = &diagnostics;
  }
  eval.images = image_resolver();
  // Pinned Data Source tables (data-sources.md 10.1); a nested pass keeps its outer tables.
  if (data_tables_) eval.data_tables = data_tables_.get();
  eval.optical_flow = [this](const ImageIntent& image, const OpticalFlowAnalysisKey& key, double seconds, std::uint8_t parts) {
    const auto analysis = request_optical_flow_analysis(image.video_source, key);
    if (!analysis) return std::shared_ptr<const OpticalFlowGrid>{};
    auto grid = analysis->grid(seconds, quality_ == EvaluationQuality::final || PlaybackCache::on_worker(), parts,
                               video_analysis_stop_);
    if (!grid) if (const auto status = analysis->status(); !status.complete && status.error.empty()) optical_flow_pending_.value = true;
    return grid;
  };
  eval.depth_ai = [this, images = eval.images](const ImageIntent& image, const DepthAiAnalysisKey& key, double seconds) -> std::shared_ptr<const ImagePixels> {
    const auto analysis = image.video ? request_depth_ai_analysis(image.video_source, key) : request_depth_ai_analysis(images(image), key);
    // Final output never renders a missing depth silently: the frame's diagnostic refuses the export.
    const auto refuse = [this](std::string message) {
      if (quality_ == EvaluationQuality::final && frame_context_ && frame_context_->diagnostics)
        frame_context_->diagnostics->report(std::move(message));
    };
    if (!analysis) {
      refuse(depth_ai_model_installed(key.model) ? "Depth (AI) analysis is unavailable for its source"
                                                 : "Depth (AI) model is not installed: " + key.model);
      return {};
    }
    auto pixels = analysis->pixels(seconds, quality_ == EvaluationQuality::final || PlaybackCache::on_worker(),
                                   DepthAiValues::relative, video_analysis_stop_);
    if (!pixels) {
      const auto status = analysis->status();
      if (!status.complete && status.error.empty()) optical_flow_pending_.value = true;
      else refuse(status.error.empty() ? "Depth (AI) frame is unavailable" : "Depth (AI) analysis failed: " + status.error);
    }
    return pixels;
  };
  eval.drawings = [this](const Document& source, const Uuid& id, double frame, Rect& bounds) {
    return drawing_field_pixels(source, id, frame, bounds);
  };
  eval.rendered_sources = [this](const Document& source, const RenderedSourceRequest& request, std::string& error) {
    return rendered_field_source(source, request, error);
  };
  // ICC-008: CMYK colors convert through the context's converter, installed for this thread's work
  // (pool tasks install their submitter's). The renderer reads the blend space from the scene.
  eval.cmyk = scene_.cmyk_converter = document_cmyk_converter(document);
  // Named inks resolve through the (sampled) Spot swatch alternates.
  const auto inks = scene_.ink_table = document_ink_table(document);
  const CmykConversionScope cmyk_scope(eval.cmyk, inks);
  scene_.blend_mode_space = document.color.blend_mode_space();
  publish_compositing_precision(scene_, document);
  const EvalContextBinding bound(context_, eval);
  // Layouts memoize on this document under the frame's inputs, independent of the walk that first
  // asks (Point Fields in Layout Fields resolve privately, not through the walk's clouds).
  const LayoutEvaluationScope layout_scope(document, eval);
  if (!composition_authored_ && !composition_depth_) begin_composition_frame(document);
  const auto started = std::chrono::steady_clock::now();
  EvaluationMetrics update;
  update.updates = 1;
  if (!active_artboard && !document.artboards().empty()) active_artboard = document.artboard().id;
  if (fail_next_) {
    const auto& changed_nodes = document.last_changed_nodes();
    const std::optional<Uuid> failed_owner = !changed_nodes.empty()
        ? std::optional<Uuid>{changed_nodes.front()} : std::nullopt;
    // A single changed Rectangle marks its own item stale.
    if (changed_nodes.size() == 1 && is_rectangle(document.find_primitive(changed_nodes.front()))) {
      const auto found = item_indices_.find(changed_nodes.front());
      if (found != item_indices_.end()) scene_.items[found->second].stale = true;
    } else if (!scene_.items.empty()) {
      scene_.items.front().stale = true;
    }
    const auto reason = std::exchange(fail_next_, std::nullopt);
    EvaluationWarning warning{failed_owner, *reason, !scene_.items.empty()};
    update.last_duration_ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - started)
                                  .count();
    totals_.updates++;
    totals_.last_duration_ms = update.last_duration_ms;
    totals_.cumulative_duration_ms += update.last_duration_ms;
    return {&scene_, std::nullopt, std::move(warning), update};
  }

  const bool structural_validation = document_id_ != document.id().text() ||
                                     structural_revision_ != document.structural_revision();
  if (structural_validation && document.validation_required() && !document.finite()) {
    std::optional<Uuid> owner;
    if (!document.artboards().empty()) owner = document.artboards().front().id;
    for (auto& item : scene_.items) item.stale = true;
    EvaluationWarning warning{owner,
        "invalid document or artboard intent cannot replace the last-valid scene", true};
    update.scene_generation = scene_.generation;
    update.last_duration_ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - started).count();
    totals_.updates += update.updates;
    totals_.last_duration_ms = update.last_duration_ms;
    totals_.cumulative_duration_ms += update.last_duration_ms;
    return {&scene_, std::nullopt, std::move(warning), update};
  }

  if (pending_text_invalidations_.empty() && document_id_ == document.id().text() &&
      document_revision_ == document.mutation_revision()) {
    if (active_artboard) return activate_artboard(*active_artboard);
    return {&scene_, std::nullopt, std::nullopt, update};
  }

  const auto layer_support = inspect_layer_3d_support(eval.authored ? *eval.authored : document);
  const auto& layer_baseline = layer_revision_baseline_ ? *layer_revision_baseline_ : scene_;
  const auto previous_layers = layer_baseline.layers_3d ? std::make_unique<EvaluatedScene>(layer_baseline) : nullptr;
#include "particle_scene_restore.inc"
  std::optional<EvaluationWarning> derived_warning;
  std::optional<EvaluationWarning> nonfatal_warning;

  // Skipped revisions are covered by the document's change log while it reaches back far enough.
  const bool revision_gap = document_id_ == document.id().text() && document_revision_ != 0 &&
      document.mutation_revision() > document_revision_ + 1;
  const auto gap_changes = revision_gap ? document.changes_since(document_revision_) : std::nullopt;
  const auto& evaluation_nodes = !pending_text_invalidations_.empty() ? pending_text_invalidations_
      : gap_changes ? gap_changes->nodes : document.last_changed_nodes();
  const bool change_affects_geometry = gap_changes ? gap_changes->affects_geometry : document.last_change_affects_geometry();
  const auto has_modifier_scope = [&](const Uuid& id) {
    if (!document.fields().empty()) return true;
    if (document.bends().empty() && document.booleans().empty() && document.generate_modifiers().empty()) return false;
    const auto executable_child = [&](const Uuid& child) {
      return document.find_bend(child) != nullptr ||
          document.find_boolean(child) != nullptr ||
          document.find_generate_modifier(child) != nullptr;
    };
    std::optional<Uuid> cursor{id};
    while (cursor) {
      if (document.find_bend(*cursor) || document.find_boolean(*cursor) ||
          document.find_generate_modifier(*cursor)) return true;
      if (const auto* children = document.children_of(*cursor);
          children && std::ranges::any_of(*children, executable_child)) return true;
      cursor = document.parent_of(*cursor);
    }
    const auto* board = document.owning_artboard(id);
    return board && std::ranges::any_of(board->children, [&](const Uuid& child) {
      const auto* bend = document.find_bend(child);
      const auto* generate = document.find_generate_modifier(child);
      return (bend && bend->children.empty()) ||
          (generate && generate->children.empty());
    });
  };
  const auto has_blend_scope = [&](const Uuid& id) {
    auto cursor = document.parent_of(id);
    while (cursor) {
      if (document.find_blend(*cursor)) return true;
      cursor = document.parent_of(*cursor);
    }
    return false;
  };
  const auto has_knife_scope = [&](Uuid id) {
    for (auto p = document.parent_of(id); p; p = document.parent_of(*p))
      if (const auto* g = document.find_generate_modifier(*p); g && g->kind == GenerateModifierKind::knife) return true;
    return false;
  };
  // A Pattern's tile and Live Fill's faces are rebuilt from their members by the full scene pass.
  // A Live Fill without children reads its parent's whole output.
  const auto childless_live_fill = [&](const Uuid& id) {
    const auto* g = document.find_group(id);
    const auto* children = document.children_of(id);
    return g && g->live_paint && (!children || children->empty());
  };
  const auto has_pattern_scope = [&](Uuid id) {
    for (auto p = document.parent_of(id); p; p = document.parent_of(*p)) {
      if (const auto* g = document.find_group(*p); g && (g->pattern || g->live_paint)) return true;
      if (const auto* children = document.children_of(*p); children && std::ranges::any_of(*children, childless_live_fill))
        return true;
    }
    return false;
  };
  // A Text whose Fields list drives it is sampled by the scene pass (text_field_sampling.hpp).
  const auto plain_text = [&](const Uuid& id) {
    const auto* text = document.find_text(id);
    return text && text->field_assignments.empty();
  };
  const bool targeted = fx_stage_preview_.empty() && !canvas_isolation_.active() && document.layers_3d.all().empty() && !appearance_reads_other_nodes(document) &&
      std::ranges::none_of(document.effectors(), [](const auto& effector) {
        return effector.kind == EffectorKind::sampler;
      }) &&
      document_id_ == document.id().text() &&
      structural_revision_ == document.structural_revision() &&
      !evaluation_nodes.empty() && document.instances().empty() &&
      (!revision_gap || (gap_changes && pending_text_invalidations_.empty())) &&
        std::ranges::all_of(evaluation_nodes, [&](const Uuid& id) {
          const auto item_index = item_indices_.find(id);
          const auto* object = document.object_of(id);
          const bool current_compositing = object &&
              (object->opacity != 1.0 || object->blend_mode != BlendMode::normal);
          const bool evaluated_compositing = item_index != item_indices_.end() &&
              !scene_.items.view()[item_index->second].composite_scopes.empty();
          // An object whose graph draws an image is drawn by its graph's carrier, built by the scene pass.
          return !graph_evaluation_.geometry.contains(id.text()) && !graph_geometry_changed_.contains(id.text()) &&
                 !graph_image_graph(document, id) &&
                 (is_rectangle(document.find_primitive(id)) || plain_text(id) ||
                  document.find_path(id) != nullptr) &&
                   item_index != item_indices_.end() && !current_compositing &&
                   !material_transport_membership_changed(document, scene_.items.view()[item_index->second]) &&
                  !perspective_ancestor(document, id, PerspectiveRole::plane) &&
                  !evaluated_compositing && !has_blend_scope(id) && !has_knife_scope(id) && !has_pattern_scope(id) &&
                  // GAME-035: a character's Draw Order may move this part; its root reorders it.
                  !document.characters.containing(id) &&
                  // A referenced leaf must also invalidate its consumers; updating
                  // only this leaf leaves their output stale.
                  !dependencies(document).has_dependents(document, id) &&
                  (!change_affects_geometry || !has_modifier_scope(id));
       });
  paint_scopes_changed_ = false;
  if (targeted) {
    // The fast path publishes updated scene items without rebuilding hierarchy
    // subtrees. Invalidate the changed leaf and its ancestor snapshots so a
    // later structural edit cannot resurrect their pre-edit DrawItems.
    for (const auto& changed : evaluation_nodes) {
      std::optional<Uuid> cursor{changed};
      while (cursor) {
        subtree_cache_.erase(*cursor);
        clone_member_cache_.erase(*cursor);
        instance_overlays_.drop_replays(*cursor);
        cursor = document.parent_of(*cursor);
      }
    }
    scene_.dirty_item_indices.clear();
    scene_.full_redraw = false;
    // The published snapshot shares the item list. The spare makes it writable without
    // copying every item; it is asked on the first write, as a leaf that fails writes nothing.
    auto& spare = scene_item_spare();
    SceneItemSpare::Storage* writable_items = nullptr;
    for (const auto& changed : evaluation_nodes) {
      ++update.flattened_rows;
      const auto index = item_indices_.at(changed);
      const DrawItem previous = scene_.items.view()[index];
      const auto* artboard = document.owning_artboard(changed);
      const auto world = document.world_matrix(changed);
      std::optional<DrawItem> item;
      if (artboard && world && document.effective_visibility(changed)) {
        if (!change_affects_geometry && pending_text_invalidations_.empty()) {
          // Paint-only commands retain the complete immutable evaluated output, including
          // Bend/Boolean geometry and mapping metadata; font/media invalidations re-derive.
          item = previous;
        } else if (const auto* rectangle = document.find_primitive(changed); is_rectangle(rectangle)) {
          item = make_primitive_item(*rectangle, base_paint(document, changed), *artboard, changed, *world, update,
                                     derived_warning);
        } else if (const auto* text = document.find_text(changed)) {
          item = make_text_item(document, *text, *artboard, changed, *world, update, derived_warning);
          if (item && derived_warning) { nonfatal_warning = std::move(derived_warning); derived_warning.reset(); }
        } else if (const auto* path = document.find_path(changed)) {
          item = make_path_item(*path, base_paint(document, path->id), *artboard, changed, *world, update, derived_warning);
        }
      }
      if (derived_warning || !item) {
        // Visibility changes alter the flattened scene and use the full traversal path.
        derived_warning.reset();
        scene_.dirty_item_indices.clear();
        scene_.full_redraw = true;
        update.scene_items_rebuilt = 0;
        break;
      }
      apply_appearance_program(document, changed, *item, &nonfatal_warning);
      bind_path_blur_sources(eval_context(), document, *item, quality_, &nonfatal_warning);
      bind_effect_fields(eval, document, *item, quality_);
      prepare_path_length_materials(*item, update, nonfatal_warning);
      ++update.appearance_resolutions;
      update.material_resolutions += std::ranges::count_if(
          item->appearance_program, [](const EvaluatedAppearanceEntry& entry) {
            return entry.kind == AppearanceEntryKind::fill;
          });
      record_effect_resolution(*item, update);
      record_shadow_reuse(previous, *item, update);
      apply_object_output(document, changed, std::span<DrawItem>{&*item, 1});
      item->stale = false;
      if (!same_geometry(previous, *item) || previous.color != item->color ||
          previous.appearance_program != item->appearance_program ||
          previous.style_program != item->style_program ||
          previous.text_paint_plan != item->text_paint_plan || previous.stale) {
        dirty = dirty ? united(*dirty, united(previous.visual_bounds, item->visual_bounds))
                      : united(previous.visual_bounds, item->visual_bounds);
        update.dirty_region_candidates += 2;
        ++update.draw_updates;
        if ((previous.color != item->color ||
             previous.appearance_program != item->appearance_program ||
             previous.style_program != item->style_program) &&
            same_geometry(previous, *item)) ++update.paint_version;
      }
      if (!writable_items) writable_items = &spare.begin_update(scene_.items);
      DrawItem& published = (*writable_items)[index];
      published = std::move(*item);
      spare.written(index);
      // The direct-leaf fast path bypasses the hierarchy traversal that
      // normally rebuilds manipulation proxies. Keep its disposable proxy in
      // lockstep with the newly published DrawItem so transform boxes and
      // parameter widgets cannot remain at the pre-drag position.
      const auto proxy = std::ranges::find(
          scene_.manipulation_proxies, changed, &ManipulationProxy::owner);
      if (proxy != scene_.manipulation_proxies.end()) {
        proxy->local_bounds = published.local_bounds;
        proxy->world_matrix = published.world_matrix;
        proxy->modifier_mappings = published.modifier_mappings;
      }
      scene_.dirty_item_indices.push_back(index);
      ++update.scene_items_rebuilt;
    }
    if (writable_items) spare.seal(scene_.items);
    if (scene_.full_redraw) {
      // Re-enter through a recursive call after invalidating the structural snapshot.
      structural_revision_ = 0;
      return evaluate(document, active_artboard);
    }
  } else {
    ++update.document_traversals;
    // The traversal publishes a new item list; the spare of the old one is of no use.
    if (scene_item_spare_) scene_item_spare_->reset();
    (void)rebuild_scene(eval, document, active_artboard, update, derived_warning,
                        nonfatal_warning, dirty);
  }
  if (derived_warning) {
#include "scene_evaluation_failure.inc"
  }
  // A hierarchy rebuild publishes a fresh scene; it keeps this evaluation's color context.
  scene_.cmyk_converter = eval.cmyk;
  scene_.ink_table = inks;
  scene_.blend_mode_space = document.color.blend_mode_space();
  publish_compositing_precision(scene_, document);
  // All renderer caches share this publication identity, including fast-path
  // paint/transform edits that do not rebuild the hierarchy.
#include "spatial_publication.inc"
  publish_layer_3d_scene(document, scene_, layer_support, previous_layers.get());
  // Particle bodies have no DrawItems. Damage both publications so advancing
  // time redraws retained pixels and hiding/removing a body erases its old image.
  const auto include_particle_bodies = [&](const EvaluatedScene& publication) {
    if (!publication.layers_3d) return;
    const auto include_program = [&](const auto& program) {
      for (const auto& command : program) {
        if (command.operation != Layer3DPaintOperation::draw_particles || !command.particles) continue;
        const auto& body = *command.particles;
        const auto bounds = transformed_bounds(
            Rect{0, 0, body.camera.width, body.camera.height}, body.board_to_world);
        if (bounds.empty()) continue;
        dirty = dirty ? united(*dirty, bounds) : bounds;
        ++update.dirty_region_candidates;
      }
    };
    include_program(publication.layers_3d->outer_program);
    for (const auto& layer : publication.layers_3d->layers) include_program(layer.body_program);
  };
  if (previous_layers) include_particle_bodies(*previous_layers);
  include_particle_bodies(scene_);
  scene_.generation++;
  scene_.document_generation = document.mutation_revision();
  scene_.quality = quality_;
  pending_text_invalidations_.clear();
  ++update.scene_publications;
#include "chromatic_backdrop_damage.inc"
  // An edit to objects nothing reads keeps the render revision (unrendered_objects.hpp). When
  // this evaluation also republished every item and paint scope as it was, the picture is the
  // previous publication's: empty damage says so. Without it a renderer cannot tell an unchanged
  // scene from an unknown change and draws the whole scene again. 3D Layer bodies are not items.
  const bool same_render_source = document_id_ == document.id().text() &&
      published_render_revision_ == document.render_revision() && published_frame_ == trim_frame_;
  if (!dirty && !scene_.full_redraw && !paint_scopes_changed_ && same_render_source &&
      !scene_.layers_3d && !previous_layers) {
    dirty = Rect{};
  }
  published_render_revision_ = document.render_revision();
  published_frame_ = trim_frame_;
  scene_.dirty_region = dirty;
  update.dirty_candidate_union_area = dirty ? area(*dirty) : 0.0;
  update.scene_generation = scene_.generation;
  update.last_duration_ms = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - started)
                                .count();
  document_revision_ = document.mutation_revision();
  structural_revision_ = document.structural_revision();
  document_id_ = document.id().text();
  totals_.updates += update.updates;
  totals_.source_path_evaluations += update.source_path_evaluations;
  totals_.path_hits += update.path_hits;
  totals_.path_misses += update.path_misses;
  totals_.draw_updates += update.draw_updates;
  totals_.dirty_region_candidates += update.dirty_region_candidates;
  totals_.dirty_candidate_union_area += update.dirty_candidate_union_area;
  totals_.scene_generation = update.scene_generation;
  totals_.geometry_version += update.geometry_version;
  totals_.paint_version += update.paint_version;
  totals_.intent_items_examined += update.intent_items_examined;
  totals_.scene_items_rebuilt += update.scene_items_rebuilt;
  totals_.document_traversals += update.document_traversals;
  totals_.scene_publications += update.scene_publications;
  totals_.active_marker_updates += update.active_marker_updates;
  totals_.group_evaluations += update.group_evaluations;
  totals_.flattened_rows += update.flattened_rows;
  totals_.text_reshapes += update.text_reshapes;
  totals_.text_outline_builds += update.text_outline_builds;
  totals_.text_paint_updates += update.text_paint_updates;
  totals_.text_transform_reuses += update.text_transform_reuses;
  totals_.text_cache_hits += update.text_cache_hits;
  totals_.text_cache_misses += update.text_cache_misses;
  totals_.text_cache_evictions += update.text_cache_evictions;
  totals_.bend_evaluations += update.bend_evaluations;
  totals_.bend_cache_hits += update.bend_cache_hits;
  totals_.bend_cache_misses += update.bend_cache_misses;
  totals_.bend_subdivided_segments += update.bend_subdivided_segments;
  totals_.stale_bend_publications_rejected += update.stale_bend_publications_rejected;
  totals_.appearance_resolutions += update.appearance_resolutions;
  totals_.appearance_owner_invalidations += update.appearance_owner_invalidations;
  totals_.appearance_visual_bounds_invalidations +=
      update.appearance_visual_bounds_invalidations;
  totals_.effect_resolutions += update.effect_resolutions;
  totals_.effect_bounds_evaluations += update.effect_bounds_evaluations;
  totals_.shadow_blur_reuses += update.shadow_blur_reuses;
  totals_.stale_effect_publications_rejected +=
      update.stale_effect_publications_rejected;
  totals_.material_resolutions += update.material_resolutions;
  totals_.material_cache_hits += update.material_cache_hits;
  totals_.material_cache_misses += update.material_cache_misses;
  totals_.material_samples += update.material_samples;
  totals_.stale_material_publications_rejected +=
      update.stale_material_publications_rejected;
  totals_.boolean_evaluations += update.boolean_evaluations;
  totals_.boolean_cache_hits += update.boolean_cache_hits;
  totals_.boolean_cache_misses += update.boolean_cache_misses;
  totals_.boolean_operation_failures += update.boolean_operation_failures;
  totals_.stale_boolean_publications_rejected += update.stale_boolean_publications_rejected;
  totals_.boolean_input_contours += update.boolean_input_contours;
  totals_.boolean_input_segments += update.boolean_input_segments;
  totals_.boolean_result_contours += update.boolean_result_contours;
  totals_.boolean_result_segments += update.boolean_result_segments;
  totals_.generate_evaluations += update.generate_evaluations;
  totals_.generate_cache_hits += update.generate_cache_hits;
  totals_.generate_cache_misses += update.generate_cache_misses;
  totals_.generate_input_segments += update.generate_input_segments;
  totals_.generate_output_segments += update.generate_output_segments;
  totals_.generate_overflows += update.generate_overflows;
  totals_.cloner_instances += update.cloner_instances;
  totals_.cloner_source_items += update.cloner_source_items;
  totals_.instance_replay_hits += update.instance_replay_hits;
  totals_.instance_replay_misses += update.instance_replay_misses;
  totals_.cloner_transform_updates += update.cloner_transform_updates;
  totals_.arc_length_table_builds += update.arc_length_table_builds;
  totals_.arc_length_cache_hits += update.arc_length_cache_hits;
  totals_.arc_length_cache_misses += update.arc_length_cache_misses;
  totals_.arc_length_evaluated_segments += update.arc_length_evaluated_segments;
  totals_.text_cache_bytes = text_cache_bytes_;
  totals_.last_duration_ms = update.last_duration_ms;
  totals_.cumulative_duration_ms += update.last_duration_ms;
  return {&scene_, dirty, std::move(nonfatal_warning), update};
}

EvaluationResult RectangleEvaluator::activate_artboard(const Uuid& active_artboard) {
  const auto started = std::chrono::steady_clock::now();
  EvaluationMetrics update;
  update.updates = 1;
  const auto selected = artboard_indices_.find(active_artboard);
  if (selected == artboard_indices_.end()) {
    EvaluationWarning warning{active_artboard, "active artboard is absent from evaluated scene", true};
    return {&scene_, std::nullopt, std::move(warning), update};
  }
  bool changed = active_artboard_index_ != selected->second;
  if (changed && active_artboard_index_ && *active_artboard_index_ < scene_.artboards.size()) {
    scene_.artboards[*active_artboard_index_].active = false;
    ++update.active_marker_updates;
  }
  if (changed) {
    scene_.artboards[selected->second].active = true;
    active_artboard_index_ = selected->second;
    ++update.active_marker_updates;
  }
  if (changed) {
    ++scene_.generation;
    scene_.full_redraw = true;
    scene_.dirty_region = scene_.artboard_bounds;
    scene_.dirty_item_indices.clear();
    ++update.scene_publications;
  }
  update.scene_generation = scene_.generation;
  update.last_duration_ms = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - started).count();
  totals_.updates += update.updates;
  totals_.scene_generation = update.scene_generation;
  totals_.scene_publications += update.scene_publications;
  totals_.active_marker_updates += update.active_marker_updates;
  totals_.last_duration_ms = update.last_duration_ms;
  totals_.cumulative_duration_ms += update.last_duration_ms;
  return {&scene_, std::nullopt, std::nullopt, update};
}

SceneItemSpare& RectangleEvaluator::scene_item_spare() {
  // The spare tracks this evaluator's own item list; a copy of the evaluator shares the pointer.
  if (!scene_item_spare_ || scene_item_spare_.use_count() != 1)
    scene_item_spare_ = std::make_shared<SceneItemSpare>();
  return *scene_item_spare_;
}

const EvaluatedScene& RectangleEvaluator::scene() const noexcept {
  const auto& source = workspace_scene_ && !workspace_evaluating_ ? *workspace_scene_ : playback_hit_
      ? std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload)->scene
      : scene_;
  return editor_camera_ ? editor_camera_scene(source) : source;
}
const EvaluationMetrics& RectangleEvaluator::totals() const noexcept { return totals_; }
void RectangleEvaluator::fail_next(std::string reason) { fail_next_ = std::move(reason); }
void RectangleEvaluator::fail_next_boolean(std::string reason) {
  fail_next_boolean_ = std::move(reason);
}

void RectangleEvaluator::set_quality(EvaluationQuality quality) noexcept {
  if (quality_ == quality) return;
  quality_ = quality;
  document_revision_ = 0;
  // A quality-only frame has no authored dirty nodes. Revisit branches and
  // point references instead of publishing an old interactive subtree as Preview.
  structural_revision_ = 0;
  subtree_cache_.clear();
  clone_member_cache_.clear();
  instance_overlays_.clear();
  appearance_probe_cache_.reset();
}

void RectangleEvaluator::set_fx_stage_preview(std::vector<FxStagePreviewSource> sources) {
  if (fx_stage_preview_ == sources) return;
  fx_stage_preview_ = std::move(sources);
  workspace_scene_.reset(); playback_hit_.reset();
  document_revision_ = 0; structural_revision_ = 0;
}

void RectangleEvaluator::set_material_channel_preview(std::vector<MaterialChannelRequest> requests) {
  if (material_channel_preview_ == requests) return;
  material_channel_preview_ = std::move(requests);
  workspace_scene_.reset(); playback_hit_.reset();
  document_revision_ = 0; structural_revision_ = 0;
  // The previewed Materials' artboards join the frame's scope (prepare_frame_scope).
  frame_scope_revision_ = ~std::uint64_t{};
}

void RectangleEvaluator::set_graph_channel_views(GraphChannelViews views) {
  if (graph_channel_views_ == views) return;
  graph_channel_views_ = std::move(views);
  workspace_scene_.reset();
  playback_hit_.reset();
  document_revision_ = 0;
  structural_revision_ = 0;
  subtree_cache_.clear();
  clone_member_cache_.clear();
}

void RectangleEvaluator::set_canvas_isolation(CanvasIsolation isolation) {
  if (canvas_isolation_ == isolation) return;
  canvas_isolation_ = std::move(isolation);
  workspace_scene_.reset();
  playback_hit_.reset();
  document_revision_ = 0;
  structural_revision_ = 0;
  subtree_cache_.clear();
  clone_member_cache_.clear();
  root_modifier_cache_.clear();
  instance_overlays_.clear();
  appearance_probe_cache_.reset();
}

void RectangleEvaluator::set_rest_bindings(std::vector<Uuid> bindings) {
  if (bindings == rest_bindings_) return;
  invalidate_owners(rest_bindings_);
  invalidate_owners(bindings);
  rest_bindings_ = std::move(bindings);
}

bool RectangleEvaluator::set_view_scale(double scale) noexcept {
  if (!is_finite(scale) || scale <= 0.0 || scale == view_scale_) return false;
  view_scale_ = scale;
  document_revision_ = 0;
  subtree_cache_.clear();
  clone_member_cache_.clear();
  instance_overlays_.clear();
  bend_cache_.clear();
  return true;
}

EvaluationQuality RectangleEvaluator::quality() const noexcept { return quality_; }

}  // namespace vecto::core
