#include "rig_pose_layer.hpp"
#include "fx_bake_binding.hpp"
#include "vecto/core/game_character_skins.hpp"  // GAME-032
#include "vecto/core/bone.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/text_effector.hpp"
#include "effect_compare_scope.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/frame_document.hpp"
#include "object_motion_resolver.hpp"
#include "animation_time_dependencies.hpp"
#include "extend_stabilization_state.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_worker.hpp"
#include "physics_clone_occurrence.hpp"
#include "physics_constraint_motion.hpp"
#include "constraint_secondary_motion.hpp"
#include "vecto/core/object_constraint.hpp"
#include "rope_loom_sources.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>
#include <unordered_set>

namespace vecto::core {

bool RectangleEvaluator::physics_cached(double frame) const {
#ifdef VECTO_HAS_PHYSICS
  if (physics_simulation_ && physics_definitions_) return physics_simulation_->cached(physics_definitions_, frame);
#else
  (void)frame;
#endif
  return true;
}
void RectangleEvaluator::reset_physics() { physics_particles_.reset(); physics_particle_frame_.reset(); physics_fluids_.clear(); physics_meshes_.clear(); physics_constraints_.clear(); physics_motors_.clear(); physics_simulation_.reset(); physics_pending_ = false; fluid_surfaces_.clear(); fluid_surface_bytes_ = 0; fluid_data_grids_.clear(); fluid_data_bytes_ = 0; }
const std::vector<PhysicsDefinition>& RectangleEvaluator::physics_definitions() const {
  static const std::vector<PhysicsDefinition> empty;
  return physics_definitions_ ? *physics_definitions_ : empty;
}
#include "physics_clone_scene.inc"
#include "physics_loom_scene.inc"

void RectangleEvaluator::set_effect_compare_targets(std::vector<EffectSelection> targets, bool mask_preview) {
  if (targets == effect_compare_targets_ && effect_compare_masks_ == mask_preview) return;
  effect_compare_masks_ = mask_preview;
  const auto mark = [this](const auto& values) {
    for (const auto& target : values)
      if (std::ranges::find(effect_compare_invalidated_definitions_, target.definition) ==
          effect_compare_invalidated_definitions_.end())
        effect_compare_invalidated_definitions_.push_back(target.definition);
  };
  mark(effect_compare_targets_); mark(targets);
  effect_compare_targets_ = std::move(targets);
}

void RectangleEvaluator::set_mask_display(std::vector<Uuid> masks, MaskDisplay display, bool combined) {
  if (masks.empty()) display = MaskDisplay::none;
  mask_display_targets_ = std::move(masks);
  mask_display_ = display;
  mask_display_combined_ = combined;
}

EvaluationResult RectangleEvaluator::evaluate_frame(
    const Document& document, double frame, std::optional<Uuid> active_artboard, const EvalContext* outer) {
  if (workspace_playback_ && !workspace_evaluating_ && !canvas_isolation_.active())
    return evaluate_workspace_frame(document, frame, active_artboard);
  if (!std::isfinite(frame)) {
    return {&scene_, std::nullopt,
            EvaluationWarning{std::nullopt,
                              "animation frame must be finite", !scene_.items.empty()},
            {}};
  }

  // Before the walk, a nested frame (graphs, physics, rig) runs in the outer evaluation.
  std::optional<EvalContextBinding> outer_bound;
  if (outer) outer_bound.emplace(context_, *outer);
  if (!outer) optical_flow_pending_.value = false;
  const auto* previous_authored = composition_authored_;
  struct RestoreAuthored { const Document*& slot; const Document* previous; ~RestoreAuthored() { slot = previous; } };
  RestoreAuthored restore_authored{composition_authored_, previous_authored};
  composition_authored_ = &document;
  begin_composition_frame(document);
  prepare_frame_scope(document);
  // Keep this document's displayed snapshot alive across cache invalidation.
  const auto previous_playback = playback_document_id_ == document.id().text() ? playback_hit_ : PlaybackValue{};
  prepare_playback(document, frame, active_artboard);
  const auto previous_trim_frame = trim_frame_;
  std::vector<AnimationSample> noise_offsets;
  const auto include_owner = [&](const Uuid& owner) { return frame_owner_in_scope(document, owner); };
  const bool has_particle_systems = std::ranges::any_of(document.generate_modifiers(), [&](const auto& system) {
    return system.kind == GenerateModifierKind::particle_system && include_owner(system.id);
  });
  auto samples = sample_animation_frame(document, frame,true,&noise_offsets,include_owner);
  // Setup Mode shows Bones as authored: their keys and poses wait until it ends.
  const auto setup_bone = [&](const AnimationSample& sample) { return rig_setup_ && bone_of(document, sample.owner); };
  std::erase_if(samples, setup_bone);
  SampledValues current;
  current.reserve(samples.size());
  std::vector<Uuid> changed;
  // Membership of `changed` (first-change order): a scan while it is small, then a
  // hash set kept in step with it, since later passes append to `changed` too.
  std::unordered_set<Uuid> changed_members;
  std::size_t changed_indexed = 0;
  const auto is_changed = [&](const Uuid& id) {
    if (changed.size() <= 64) return std::ranges::find(changed, id) != changed.end();
    if (changed_indexed > changed.size()) { changed_members.clear(); changed_indexed = 0; }
    for (; changed_indexed < changed.size(); ++changed_indexed) changed_members.insert(changed[changed_indexed]);
    return changed_members.contains(id);
  };
  bool graph_overlay_only = true;
  const auto append_owner = [&](const Uuid& owner, bool underlying_change = true) {
    if (!include_owner(owner)) return;
    graph_overlay_only &= !underlying_change;
    for (const auto& affected : animation_affected_owners(document,owner))
      if (!is_changed(affected)) changed.push_back(affected);
  };
  for (const auto& definition : effect_compare_invalidated_definitions_) append_owner(definition);
  auto forced = std::exchange(forced_invalidations_, {});
  for (const auto& owner : forced) append_owner(owner);
  for (const auto& sample : samples) {
    const auto key = sample_key(sample);
    auto value = sampled_value(sample);
    const auto previous = animation_samples_.find(key);
    if (previous == animation_samples_.end() || previous->second.owner != value.owner ||
        !animation_value_equal(previous->second.value, value.value))
      append_owner(value.owner, !value.graph_parameter);
    current.try_emplace(key, std::move(value));
  }
  for (const auto& [key, value] : animation_samples_)
    if (!current.contains(key)) append_owner(value.owner, !value.graph_parameter);
  if (trim_frame_ != frame) {
    for (const auto& field : document.fields()) {
      const auto* previous = animation_document_ ? animation_document_->find_field(field.id) : nullptr;
      // Object motion changes with time even while its sources' own samples hold.
      const auto moving = [](const FieldIntent& value) {
        return value.kind == FieldKind::object && object_field_motion(value.object.attribute);
      };
      if (field.kind == FieldKind::time || field.kind == FieldKind::growth || field.kind == FieldKind::sound || field.kind == FieldKind::point || field.kind == FieldKind::particle_property || moving(field) ||
          (previous && (previous->kind == FieldKind::time || previous->kind == FieldKind::growth || previous->kind == FieldKind::sound || previous->kind == FieldKind::point || previous->kind == FieldKind::particle_property || moving(*previous)))) append_owner(field.id);
    }
    for (const auto& image : document.raster.images()) if (image.video || image.gltf) append_owner(image.id);
    // Objects whose Material graph changes with time (Time nodes, Image Texture frame ranges).
    for (const auto& tag : document.surface_materials.all().tags) {
      const auto* graph = document.surface_materials.graph(tag.material);
      if (graph && material_graph_uses_time(*graph)) append_owner(tag.owner);
    }
    for (const auto& group : document.groups())
      if (group.particles_3d || group.recording || group.composition || group.alembic || group.alembic_proxy) append_owner(group.id);
    // Held cels keep their branch: only a change of exposed drawing or tween in-between invalidates.
    for (const auto& group : document.groups())
      if (group.drawing_sheet && (exposed_drawing(*group.drawing_sheet, trim_frame_) != exposed_drawing(*group.drawing_sheet, frame) ||
                                  drawing_tween_at(*group.drawing_sheet, trim_frame_) != drawing_tween_at(*group.drawing_sheet, frame)))
        append_owner(group.id);
    const auto echo_owner = [&](const auto& owner, const auto& layers) {
      if (field_echo_history_frames(layers, document.composed_read_animation_tracks())) append_owner(owner);
    };
    for (const auto& item : document.effectors()) echo_owner(item.id, item.fields);
    for (const auto& item : document.bends()) echo_owner(item.id, item.field_assignments);
    for (const auto& item : document.primitives()) echo_owner(item.id, item.field_assignments);
    for (const auto& item : document.texts()) echo_owner(item.id, item.field_assignments);
    for (const auto& item : document.raster.images()) echo_owner(item.id, item.field_assignments);
    for (const auto& item : document.generate_modifiers()) echo_owner(item.id, item.field_assignments);
    for (const auto& item : document.groups()) echo_owner(item.id, item.layout_fields);
    for (const auto& style : document.appearance.style_definitions())
      for (const auto& effect : style.effects) echo_owner(style.id, effect.fields);
    for (const auto& effector : document.effectors()) {
      const auto* previous = animation_document_ ? animation_document_->find_effector(effector.id) : nullptr;
      if (time_driven_effector(effector) || (previous && time_driven_effector(*previous))) append_owner(effector.id);
    }
    // Input-history effects (Temporal Stability and the like) hold while nothing they read moves.
    std::optional<bool> input_moves;
    const auto style_clock = [&](const StyleDefinitionIntent& definition) {
      if (time_driven_style(definition, false)) return true;
      if (!time_driven_style(definition)) return false;
      if (!input_moves) input_moves = playback_input_moves(document);
      return *input_moves;
    };
    for (const auto& definition : document.appearance.style_definitions()) {
      const auto* previous = animation_document_ ? animation_document_->appearance.find_style_definition(definition.id) : nullptr;
      if (style_clock(definition) || (previous && style_clock(*previous))) append_owner(definition.id);
    }
    for (const auto& generate : document.generate_modifiers()) {
      const auto* previous = animation_document_ ? animation_document_->find_generate_modifier(generate.id) : nullptr;
      if (time_driven_trim(generate) || (previous && time_driven_trim(*previous))) append_owner(generate.id);
      if (time_driven_halftone(generate) || (previous && time_driven_halftone(*previous))) append_owner(generate.id);
      const auto speed_lines = [](const GenerateModifierIntent& value) {
        return value.kind == GenerateModifierKind::speed_lines && speed_lines_time_driven(value.speed_lines.lines);
      };
      if (speed_lines(generate) || (previous && speed_lines(*previous))) append_owner(generate.id);
      if (generate.kind == GenerateModifierKind::automata || (clones_child_sources(generate.kind) &&
          (time_driven_path(generate) || (previous && time_driven_path(*previous))))) append_owner(generate.id);
      // Time-shifted members show other frames even while the current sources hold.
      if (cloner_time_offset_active(document, generate) ||
          (previous && cloner_time_offset_active(*animation_document_, *previous))) append_owner(generate.id);
    }
    for (const auto& point : document.point_generators()) {
      const auto* previous = animation_document_ ? animation_document_->find_point_generator(point.id) : nullptr;
      if (time_driven_path(point) || (previous && time_driven_path(*previous))) append_owner(point.id);
    }
  }
  trim_frame_ = frame;
  const bool source_changed =
      animation_source_revision_ != document.mutation_revision() ||
      !animation_document_ || animation_document_->id() != document.id();
  // A multi-object edit may publish several authored mutations at once. The
  // final last-change list covers only its final mutation; the document's
  // change log covers the skipped source revisions.
  const bool source_gap = source_changed && animation_document_ &&
      animation_document_->id() == document.id() &&
      document.mutation_revision() > animation_source_revision_ + 1;
  const auto gap_changes = source_gap ? document.changes_since(animation_source_revision_) : std::nullopt;
  const auto& source_nodes = gap_changes ? gap_changes->nodes : document.last_changed_nodes();
  const bool source_geometry = gap_changes ? gap_changes->affects_geometry : document.last_change_affects_geometry();
  if (source_changed || fail_next_)
    for (const auto& owner : source_nodes) append_owner(owner);
  // Mode edits/playback and authored source paints reuse existing Blend paths.
  // Other animated properties, procedural motion and physics stay conservative.
  bool paint_only_frame = (!source_changed || !source_geometry) &&
      !changed.empty() && !has_particle_systems && document.physics.rigid_bodies().empty() && document.physics.ropes().empty() && document.physics.fluids().empty() &&
      effect_compare_invalidated_definitions_.empty() &&
      std::ranges::all_of(changed, [&](const Uuid& id) {
        if (const auto* blend = document.find_blend(id)) {
          const auto* previous = animation_document_ ? animation_document_->find_blend(id) : nullptr;
          if (!previous) return false;
          return same_blend_geometry(*blend, *previous);
        }
        return source_changed && samples.empty() && animation_samples_.empty() &&
            std::ranges::find(source_nodes, id) != source_nodes.end();
      }) &&
      std::ranges::all_of(samples, [](const AnimationSample& s) { return blend_paint_property(s.property); }) &&
      std::ranges::all_of(animation_samples_, [](const auto& entry) { return entry.second.blend_paint; });

  // Skipped source revisions the change log no longer covers: the synthetic
  // frame revision must not hide them from scene invalidation.
  if (source_gap && !gap_changes) {
    subtree_cache_.clear();
    clone_member_cache_.clear();
    instance_overlays_.clear();
    structural_revision_ = 0;
  }
  // Every frame starts from authored intent, as a fresh evaluation does: samples, normalized and
  // derived companions, graph writes and physics poses never carry over from the previous frame.
  animation_document_ = document;
  apply_animation_samples(*animation_document_, samples, document_revision_, changed);
  apply_game_character_skins(*animation_document_, &changed);  // GAME-032: the active Skin's drawings
  // Image Trace nodes render and trace the graph images they read through this evaluator's
  // renderer: off the evaluation thread on the desktop, waited for by output.
  graph_cache_.rendered_images = appearance_probe_renderer_.image;
  auto graph_evaluation = evaluate_node_graphs(*animation_document_, frame, &document, &graph_cache_, {},
      {quality_, {view_scale_, 0, 0, view_scale_, 0, 0}, {}}, include_owner, image_resolver(), sound_audio_resolver(),
      -1, {}, outer, data_tables_.get());
  if (graph_evaluation.pending) optical_flow_pending_.value = true;
  graph_geometry_changed_.clear();
  bool geometry_changed = false;
  for (const auto& [owner, geometry] : graph_evaluation.geometry) {
    const auto previous = graph_evaluation_.geometry.find(owner);
    if (previous == graph_evaluation_.geometry.end() || previous->second != geometry) {
      append_owner(Uuid{owner}); graph_geometry_changed_.insert(owner); geometry_changed = true;
    }
  }
  for (const auto& [owner, geometry] : graph_evaluation_.geometry)
    if (!graph_evaluation.geometry.contains(owner)) {
      append_owner(Uuid{owner}); graph_geometry_changed_.insert(owner); geometry_changed = true;
    }
  // A Rasterize node's geometry redraws only its object's image (procedural-materials.md 4.1).
  for (const auto& [key, geometry] : graph_evaluation.rasterized) {
    const auto previous = graph_evaluation_.rasterized.find(key);
    if (previous == graph_evaluation_.rasterized.end() || previous->second != geometry) append_owner(Uuid{key.substr(0, key.find(':'))});
  }
  for (const auto& [key, geometry] : graph_evaluation_.rasterized)
    if (!graph_evaluation.rasterized.contains(key)) append_owner(Uuid{key.substr(0, key.find(':'))});
  // A Field wired into an FX node's socket redraws its object when it changes (MAT-012).
  for (const auto& [key, field] : graph_evaluation.fx_fields) {
    const auto previous = graph_evaluation_.fx_fields.find(key);
    if (previous == graph_evaluation_.fx_fields.end() || previous->second != field) append_owner(Uuid{key.substr(0, key.find(':'))});
  }
  for (const auto& [key, field] : graph_evaluation_.fx_fields)
    if (!graph_evaluation.fx_fields.contains(key)) append_owner(Uuid{key.substr(0, key.find(':'))});
  graph_evaluation_ = std::move(graph_evaluation);
  const auto& graph_result = graph_evaluation_;
  paint_only_frame |= graph_overlay_only && !source_changed &&
      !has_particle_systems && document.physics.rigid_bodies().empty() && document.physics.ropes().empty() && document.physics.fluids().empty();
  if (geometry_changed) paint_only_frame = false;
  SampledValues current_graph;
  current_graph.reserve(graph_result.writes.size());
  for (const auto& sample : graph_result.writes) {
    const auto key = sample_key(sample);
    auto value = sampled_value(sample);
    const auto previous = graph_samples_.find(key);
    if (previous == graph_samples_.end() || previous->second.owner != value.owner ||
        !animation_value_equal(previous->second.value, value.value)) {
      append_owner(value.owner); paint_only_frame &= value.paint;
      if (previous != graph_samples_.end()) {
        append_owner(previous->second.owner); paint_only_frame &= previous->second.paint;
      }
    }
    current_graph.try_emplace(key, std::move(value));
  }
  for (const auto& [key, value] : graph_samples_) if (!current_graph.contains(key)) {
    append_owner(value.owner); paint_only_frame &= value.paint;
  }
  // FX Graph values change only the object evaluating them (fx_graph.hpp).
  std::unordered_map<std::string, AnimationValue> current_fx;
  current_fx.reserve(graph_result.fx_overrides.size());
  for (const auto& driven : graph_result.fx_overrides) {
    // Per-pass values of one parameter differ by their writer (fx_graph_pass_writer).
    auto key = driven.object.text() + ':' + driven.sample.property + ':' + driven.sample.track.text();
    const auto previous = fx_graph_values_.find(key);
    if (previous == fx_graph_values_.end() || !animation_value_equal(previous->second, driven.sample.value)) {
      append_owner(driven.object);
      paint_only_frame = false;
    }
    current_fx.insert_or_assign(std::move(key), driven.sample.value);
  }
  for (const auto& [key, value] : fx_graph_values_)
    if (!current_fx.contains(key)) {
      append_owner(Uuid{std::string_view(key).substr(0, key.find(':'))});
      paint_only_frame = false;
    }
  fx_graph_values_ = std::move(current_fx);
  const auto before_extend = changed.size();
  begin_extend_frame(document, frame, changed);
  // Temporal Extend lookahead re-evaluates geometry even while inputs are held.
  if (changed.size() != before_extend) paint_only_frame = false;
  if (begin_trail_frame(document, frame, active_artboard, changed)) {
    graph_overlay_only = false;
    paint_only_frame = false;
  }
  const ExtendFrameScope extend_frame_scope{extend_stabilization_};
  // Spring and Delay keep moving after their drivers stop, like simulations.
  const bool has_history_constraints = std::ranges::any_of(document.object_constraints.all(), [](const auto& stack) {
    return std::ranges::any_of(stack.tags, [](const auto& tag) { return constraint_kind_has_history(tag.kind); });
  });
  // Track tags follow footage samples: their result changes with the frame alone.
  const bool has_time_constraints = has_history_constraints || std::ranges::any_of(document.object_constraints.all(), [](const auto& stack) {
    return std::ranges::any_of(stack.tags, [](const auto& tag) { return constraint_kind_time_driven(tag.kind); });
  });
  const bool frame_changed = document_revision_ == 0 || source_changed || !changed.empty() ||
      !effect_compare_invalidated_definitions_.empty() || has_time_constraints ||
      !document.physics.rigid_bodies().empty() || !document.physics.ropes().empty() || !document.physics.fluids().empty() || has_particle_systems || fail_next_.has_value();
  const auto revision = frame_changed
      ? std::max(document_revision_ + 1, document.mutation_revision())
      : document_revision_;
  std::vector<std::pair<Uuid, TransformIntent>> graph_inputs;
  std::vector<std::function<void()>> graph_object_inputs;
  std::vector<AnimationSample> graph_base_values;
  for (const auto& write : graph_result.writes)
    if (const auto value = write.binding ? bound_value(write.binding, *animation_document_, write.owner) : std::nullopt)
      graph_base_values.push_back({{}, write.owner, write.property, *value});
  std::vector<Uuid> graph_intrinsic_owners;
  for (const auto& write : graph_result.writes) {
    if (write.property.starts_with("transform.") || write.property.starts_with("appearance.") ||
        std::ranges::find(graph_intrinsic_owners, write.owner) != graph_intrinsic_owners.end()) continue;
    graph_intrinsic_owners.push_back(write.owner);
    // A sampled property can normalize companion values (text ranges, primitive
    // dimensions, etc.). Restore the complete incoming record, not just its socket.
    // Restoration reacquires the record: a playback snapshot retained in between
    // shares the copy-on-write storage a reference captured here would point into.
    animation_document_->mutable_visit_node(write.owner, [&](auto& target) {
      using Record = std::remove_cvref_t<decltype(target)>;
      graph_object_inputs.emplace_back([this, owner = write.owner, before = target] {
        if (auto* current = animation_document_->mutable_find<Record>(owner)) *current = before;
      });
    });
  }
  for (const auto& write : graph_result.writes)
    if (std::ranges::none_of(graph_inputs, [&](const auto& input) { return input.first == write.owner; }))
      if (const auto* transform = animation_document_->transform_of(write.owner)) graph_inputs.emplace_back(write.owner, *transform);
  std::vector<std::pair<Uuid, std::vector<PathContourIntent>>> binding_inputs;
  for (const auto& path : animation_document_->paths())
    if (has_path_point_bindings(path)) binding_inputs.emplace_back(path.id, path.contours);
  apply_graph_writes(*animation_document_, graph_result.writes, revision, changed);
  apply_fx_graph_overrides(*animation_document_, graph_result.fx_overrides);
  // Poses tags blend over the animated and driven values; their writes invalidate like graph writes.
  SampledValues current_poses;
  // Like graph writes, pose writes are derived: the published snapshot keeps the rig's own values.
  std::vector<AnimationSample> pose_base_values;
  auto pose_writes = rig_pose_samples(*animation_document_);
  std::erase_if(pose_writes, setup_bone);
  for (const auto& write : pose_writes)
    if (const auto value = write.binding ? bound_value(write.binding, *animation_document_, write.owner) : std::nullopt)
      pose_base_values.push_back({{}, write.owner, write.property, *value, write.binding});
  if (!pose_writes.empty()) apply_animation_samples(*animation_document_, pose_writes, revision, changed);
  for (const auto& sample : pose_writes) {
    auto value = sampled_value(sample);
    const auto previous = pose_samples_.find(sample_key(sample));
    if (previous == pose_samples_.end() || !animation_value_equal(previous->second.value, value.value)) {
      append_owner(value.owner);
      paint_only_frame = false;
    }
    current_poses.try_emplace(sample_key(sample), std::move(value));
  }
  for (const auto& [key, value] : pose_samples_)
    if (!current_poses.contains(key)) { append_owner(value.owner); paint_only_frame = false; }
  pose_samples_ = std::move(current_poses);
  pose_writes_ = pose_writes;
  // Restore persisted fallback poses before random/reverse samples; failed/missing
  // source evaluation must never hold a pose left by a previous playback frame.
  retain_alembic_poses(*animation_document_, document);
  sample_alembic_references(*animation_document_, frame);
#include "physics_frame_stage.inc"
  // Bones and constraint tags (IK Chains included) read sampled, graph- and
  // physics-driven targets. Their mappings live only on this snapshot
  // (Document::rig_mapping), never in authored or keyed values.
  if (rig_setup_) {
    // Setup Mode solves no tags: whatever they moved returns to its authored place.
    for (const auto& [id, mapping] : constraint_pass_.mapped) append_owner(id);
    for (const auto& [id, lambda] : constraint_pass_.stretched) append_owner(id);
    constraint_pass_ = {};
  } else if (!constraint_pass_.mapped.empty() || !constraint_pass_.tags.empty() || !constraint_pass_.stretched.empty() ||
      has_object_constraints(*animation_document_) || has_rig(*animation_document_)) {
    EvalContext constraint_fields;
    constraint_fields.authored = &document; constraint_fields.sampled = &*animation_document_; constraint_fields.frame = frame;
    constraint_fields.audio = [this](const auto& source) { return sound_audio(source); };
    // Simulated bodies hold their poses; Kinematic ones already follow their tags.
    std::vector<ConstraintPhysicsBody> constraint_bodies;
#ifdef VECTO_HAS_PHYSICS
    if (physics_definitions_)
      constraint_bodies = constraint_physics_bodies(*animation_document_, *physics_definitions_, physics_poses);
#endif
    // Spring and Delay offsets come from their own fixed-step history of `document`.
    std::vector<ConstraintSecondaryOffset> secondary;
    if (has_history_constraints) {
      if (!secondary_motion_) secondary_motion_ = std::make_shared<ConstraintSecondaryMotion>();
      secondary = secondary_motion_->offsets(document, frame);
    } else {
      secondary_motion_.reset();
    }
    const auto before_constraints = changed.size();
    constraint_pass_ = solve_object_constraints(*animation_document_, constraint_fields, constraint_pass_, changed,
                                                {.bodies = constraint_bodies, .secondary = secondary,
                                                 .final_quality = quality_ == EvaluationQuality::final});
    if (secondary_motion_) secondary_motion_->annotate(constraint_pass_.tags);
    // Constraints can move objects on frames whose samples changed nothing (a settling
    // Spring, a Delay catching up): those are transform changes, never paint only.
    if (changed.size() != before_constraints) paint_only_frame = false;
  }
  apply_animation_samples(*animation_document_, {}, revision, changed);
  apply_path_point_bindings(*animation_document_);
  if (paint_only_frame) animation_document_->last_change_affects_geometry_ = false;
  // Evaluated paths/paint retain evolved noise. The inspector's frame document
  // exposes the keyed/authored offset, never a time-derived companion value.
  const auto restore_noise_offsets = [&] {
    // Inspector/keying sees animation input, never a graph's or a pose's derived value.
    if (!pose_base_values.empty()) {
      // Posed transforms move into the evaluation-only mapping, so handles and overlays follow.
      std::vector<std::pair<Uuid, AffineTransform>> posed;
      for (const auto& base : pose_base_values)
        if (base.property.starts_with("transform.") && std::ranges::none_of(posed, [&](const auto& entry) { return entry.first == base.owner; }))
          if (const auto* transform = animation_document_->transform_of(base.owner)) posed.emplace_back(base.owner, affine_from(*transform));
      apply_animation_samples(*animation_document_, pose_base_values, revision, changed);
      for (const auto& [owner, matrix] : posed)
        if (const auto* transform = animation_document_->transform_of(owner))
          if (const auto own = inverse(affine_from(*transform))) fold_rig_mapping(*animation_document_, owner, compose(matrix, *own));
    }
    apply_animation_samples(*animation_document_, graph_base_values, revision, changed);
    for (const auto& restore : graph_object_inputs) restore();
    if (paint_only_frame) animation_document_->last_change_affects_geometry_ = false;
    for (const auto& [owner, transform] : graph_inputs)
      if (auto* target = animation_document_->mutable_transform(owner)) *target = transform;
    if (!noise_offsets.empty()) apply_animation_samples(*animation_document_, noise_offsets, revision, changed);
    if (paint_only_frame) animation_document_->last_change_affects_geometry_ = false;
    for (const auto& [owner, contours] : binding_inputs)
      if (auto* path = animation_document_->mutable_find<PathIntent>(owner)) path->contours = contours;
    apply_path_point_bindings(*animation_document_);
  };
  const ScopedEffectCompare comparing(*animation_document_, effect_compare_targets_, effect_compare_masks_);
  const ScopedEffectCompare unused(*animation_document_, history_unused_effects_, false, true);
  // Published object motion: the frame's poses differentiated at neighbouring probe
  // times. A dynamic probe re-runs every transform driver except the simulation itself,
  // whose published velocity extrapolates its poses; it resolves no motion (its Strength
  // Fields read none), so motion never depends on itself.
  const bool motion_constraints = has_object_constraints(*animation_document_) || has_rig(*animation_document_);
  ObjectMotionResolver motion(document, *animation_document_, frame,
      [this, &document, frame, has_history_constraints, motion_constraints
#ifdef VECTO_HAS_PHYSICS
       , poses = physics_poses
#endif
      ](double at) -> std::shared_ptr<const Document> {
#ifdef VECTO_HAS_PHYSICS
        // Published velocities extrapolate simulated poses only near this frame.
        if (!poses.empty() && std::abs(at - frame) > 1.0) return nullptr;
#endif
        // Track Samples read inside this frame's shutter (motion-tracking.md 12.3).
        EvalContext shutter;
        shutter.shutter_center = frame;
        auto probe = std::make_shared<Document>(
            sampled_document_at_frame(document, at, document.mutation_revision() + 1, {}, false, &shutter).scratch());
#ifdef VECTO_HAS_PHYSICS
        std::vector<PhysicsPose> moved;
        moved.reserve(poses.size());
        for (const auto& pose : poses) {
          const auto* board = document.owning_artboard(pose.owner);
          const double fps = board ? board->timeline.fps : document.timeline().fps;
          moved.push_back(extrapolate_physics_pose(pose, fps > 0 ? (at - frame) / fps : 0.0));
        }
        std::vector<Uuid> ignored;
        if (!moved.empty()) apply_physics_poses(*probe, document, moved, ignored);
#endif
        if (motion_constraints) {
          EvalContext fields;
          fields.authored = &document; fields.sampled = probe.get(); fields.frame = at; fields.shutter_center = frame;
          fields.audio = [this](const auto& source) { return sound_audio(source); };
          std::vector<ConstraintPhysicsBody> bodies;
#ifdef VECTO_HAS_PHYSICS
          if (physics_definitions_) bodies = constraint_physics_bodies(*probe, *physics_definitions_, moved);
#endif
          std::vector<ConstraintSecondaryOffset> secondary;
          if (has_history_constraints && secondary_motion_) secondary = secondary_motion_->offsets(document, at);
          std::vector<Uuid> solved;
          (void)solve_object_constraints(*probe, fields, {}, solved, {.bodies = bodies, .secondary = secondary,
                                                                     .final_quality = quality_ == EvaluationQuality::final});
        }
        return probe;
      });
  // The frame's Field inputs; nested evaluations keep the outer graph capture chains.
  EvalDiagnostics frame_diagnostics;
  EvalContext frame_inputs;
  frame_inputs.authored = &document; frame_inputs.sampled = &*animation_document_; frame_inputs.frame = frame;
  frame_inputs.motion = [&motion](const Uuid& owner) { return motion(owner); };
  frame_inputs.motion_pose = [&motion](const Uuid& owner, double at) { return motion.world_at(owner, at); };
  frame_inputs.audio = [this](const auto& source) { return sound_audio(source); };
  frame_inputs.diagnostics = &frame_diagnostics;
  if (outer) {
    frame_inputs.drawings = outer->drawings;
    frame_inputs.geometry_captures = outer->geometry_captures;
    frame_inputs.raycast_captures = outer->raycast_captures;
  }
  const EvalContextBinding framed(frame_context_, frame_inputs);
  if (restore_playback(document)) {
    trim_frame_ = previous_trim_frame; // differences remain relative to the last actual evaluation
    // So do forced invalidations: after a preview candidate, the next evaluated document may
    // share its revision, and only these name the owners the candidate changed.
    forced_invalidations_.insert(forced_invalidations_.begin(), forced.begin(), forced.end());
    const auto cached = std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload);
    restore_noise_offsets();
    return {&cached->scene, std::nullopt, cached->warning, {}};
  }
  // Published media selects an explicit invalidation list. Include sampled
  // dependents too: a Field query can change graph writes during that refresh.
  if (!pending_text_invalidations_.empty())
    for (const auto& owner : changed)
      if (std::ranges::find(pending_text_invalidations_, owner) == pending_text_invalidations_.end())
        pending_text_invalidations_.push_back(owner);
  // The sampled frame's change covers everything since the last evaluated frame.
  if (revision > document_revision_) animation_document_->change_log_.retarget(document_revision_, revision);
  particle_derived_owners_.clear();
  for (const auto& write : graph_result.writes) particle_derived_owners_.push_back(write.owner);
  for (const auto& write : pose_writes) particle_derived_owners_.push_back(write.owner);
#ifdef VECTO_HAS_PHYSICS
  for (const auto& pose : physics_poses) particle_derived_owners_.push_back(pose.owner);
#endif
  struct ParticleHistoryScope final {
    const Document*& source;
    ~ParticleHistoryScope() { source = nullptr; }
  } particle_history{particle_history_document_ = &document};
  auto result = [&] {
    const auto* baseline = previous_playback
        ? &std::static_pointer_cast<const PlaybackScene>(previous_playback->payload)->scene : nullptr;
    struct RestoreBaseline {
      const EvaluatedScene*& slot; const EvaluatedScene* previous;
      ~RestoreBaseline() { slot = previous; }
    } restore{layer_revision_baseline_, layer_revision_baseline_};
    layer_revision_baseline_ = baseline;
    return evaluate(*animation_document_, active_artboard);
  }();
  for (const auto& group : animation_document_->groups())
    if (const auto diagnostic = animation_document_->alembic_diagnostic(group.id); group.alembic_proxy && !diagnostic.empty())
      result.warning = EvaluationWarning{group.id, std::string(diagnostic), false};
  if (auto echo = frame_diagnostics.warning(); !echo.empty()) result.warning = EvaluationWarning{std::nullopt, std::move(echo), false};
  const auto dither_time = [frame](const auto& fx) {
    return evolving_dither(fx.dither) ? std::floor(frame) : 0.0;
  };
  const auto bind_dither_time = [&dither_time](auto& styles) {
    if (std::ranges::none_of(std::as_const(styles), [&](const auto& style) {
          return std::ranges::any_of(style.effects, [&](const auto& fx) { return fx.type == EffectType::dither && fx.dither_frame != dither_time(fx); });
        })) return;
    for (auto& style : styles)
      for (auto& fx : style.effects)
        if (fx.type == EffectType::dither)
          fx.dither_frame = dither_time(fx);
  };
  // Keep published display lists shared until a time-dependent paint value changes.
  if (std::ranges::any_of(scene_.items.view(), [&](const auto& item) {
        return std::ranges::any_of(item.style_program, [&](const auto& style) {
          return std::ranges::any_of(style.effects, [&](const auto& fx) {
            return fx.type == EffectType::dither && fx.dither_frame != dither_time(fx);
          });
        });
      }))
    for (auto& item : scene_.items.edit()) bind_dither_time(item.style_program);
  for (auto& scope : scene_.paint_scopes) bind_dither_time(scope.filters);
  // Before temporal binding: a valid bake skips the upstream neighbour-frame work too.
  bind_fx_bakes(document, frame, scene_);
  if (mask_temporal_capture_) bind_echo_history(document, frame, active_artboard, result);
  if (!result.warning || !result.warning->stale_cache) effect_compare_invalidated_definitions_.clear();
  for (const auto& chain : constraint_pass_.chains)
    if (!chain.problem.empty()) { result.warning = EvaluationWarning{chain.root, chain.problem, false}; break; }
  if (!physics_warning.empty()) result.warning = EvaluationWarning{std::nullopt, physics_warning, false};
  if (!graph_result.diagnostics.empty()) result.warning = EvaluationWarning{
      graph_result.diagnostics.front().graph.owner, graph_result.diagnostics.front().message, false};
  animation_samples_ = std::move(current);
  graph_samples_ = std::move(current_graph);
  animation_source_revision_ = document.mutation_revision();

  if (!result.warning) {
    const auto missing = std::ranges::find_if(
        document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
          return track.enabled && !animatable_property_type(
              document, track.owner, track.property);
        });
    if (missing != document.composed_read_animation_tracks().end()) {
      result.warning = EvaluationWarning{
          document.contains_node(missing->owner)
              ? std::optional<Uuid>{missing->owner} : std::nullopt,
          "Animation track references a missing node or property: " +
              missing->property,
          false};
    }
  }
  retain_playback(result);
  restore_noise_offsets();
  return result;
}

}  // namespace vecto::core
