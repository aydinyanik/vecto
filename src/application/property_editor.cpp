#include "vecto/core/editor_core.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/character_draw_order.hpp"  // GAME-035
#include "vecto/core/material_object.hpp"
#include "vecto/core/property_definitions.hpp"
#include "path_animation_edit.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/blend_spacing_animation.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/filter_layer_animation.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/text_typography_edit.hpp"
#include "vecto/core/document_algorithms.hpp"

#include "generate_property_editor.hpp"
#include "procedural_animation_edit.hpp"
#include "generate_property_eligibility.hpp"
#include "cloner_property_editor.hpp"
#include "object_intent_edit.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/radial_deformer.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/wave_deformer.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics_force.hpp"
#include "solid_property_edits.hpp"
#include "layer_3d_export_edits.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include "../evaluation/particles_3d_surface.hpp"
#include "vecto/core/object_field_settings.hpp"
#include "vecto/core/rope.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}
ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

bool numeric_property(std::string_view id) noexcept {
  if (spatial_number(id) || camera_number(id) || bone_number(id)) return true;
  if (id.starts_with("particles3d.")) return true;
  if (composition_number(id)) return true;
  if (perspective_number(id)) return true;
  if (const auto* spec = qr_code_property(id)) return std::holds_alternative<double>(spec->read(QrCodeIntent{}));
  if (const auto* spec = barcode_property(id)) return std::holds_alternative<double>(spec->read(BarcodeIntent{}));
  if (const auto* spec = text_typography_property(id)) return std::holds_alternative<double>(spec->initial);
  return id == kRopeStretchiness || id == kPrimitiveWidth || id == kPrimitiveHeight ||
         id == kPrimitiveCornerRadius || id == kTextSize ||
         id == kTextTracking || id == kTextLeading || id == kTextFrameWidth ||
         id == kTextFrameHeight || id == kTextPathContour ||
         id == kTextPathStart || id == kTextPathEnd ||
         id == kTextPathNormalOffset || id == kTextFontWeight ||
         id == kTextFontStretch || id == kTransformPositionX ||
         id == kTransformPositionY || id == kTransformRotation ||
         id == kTransformScaleX || id == kTransformScaleY ||
         id == kTransformOriginX || id == kTransformOriginY ||
         id == kBendStrength || id == kBendStart || id == kBendEnd ||
         id == kBendWidth || id == kBendHeight || id == kDeformerAmplitude ||
         id == kDeformerFrequency || id == kDeformerPhase ||
         id == kDeformerAmount ||
         std::ranges::find(kEnvelopeCornerProperties, id) !=
             kEnvelopeCornerProperties.end() ||
         id == kPerspectiveHorizontal || id == kPerspectiveVertical ||
         id == kWarpColumns || id == kWarpRows || id == kNoiseStrength ||
         id == kNoiseOffset || id == kNoiseAngle || id == kNoiseIterations ||
         std::ranges::find(kEffectorFieldNumericProperties, id) !=
             kEffectorFieldNumericProperties.end() ||
         std::ranges::find(kScalarNoiseSpecialNumericProperties, id) !=
             kScalarNoiseSpecialNumericProperties.end() ||
         id == kSplineOffset || id == kSplineScale ||
         id == kSplineRotation || id == kSplineNormalOffset ||
         id == kCurlOffset || id == kCurlCoil || id == kCurlAmount || id == kRadialCenterX ||
         id == kRadialCenterY || id == kRadialRadius ||
         id == kBlendIntermediateCount || id == kBlendDistance ||
         id == kBlendRangeStart || id == kBlendRangeEnd || id == kBlendRangeOffset ||
         id == kPrimitiveWidth || id == kPrimitiveSize ||
         id == kPrimitiveHeight || id == kPrimitiveRadius ||
         id == kPrimitiveInnerRadius || id == kPrimitiveStartAngle ||
         id == kPrimitiveSweepAngle || id == kPrimitivePointCount ||
         id == kPrimitiveRoseNumerator || id == kPrimitiveRoseDenominator ||
         id == kPrimitiveMaurerRoseN || id == kPrimitiveMaurerRoseD ||
         id == kPrimitiveLissajousFrequencyX || id == kPrimitiveLissajousFrequencyY ||
         id == kPrimitiveLissajousPhase ||
         id == kPrimitiveHypocycloidCusps || id == kPrimitiveHypocycloidLevels ||
         id == kPrimitiveHypocycloidPhase || id == kPrimitiveFractalAlgorithm ||
         id == kPrimitiveFractalOrder ||
         id == kPrimitiveCornerRadius || id == kPrimitiveInnerCornerRadius ||
         id == kPrimitiveThickness || id == kPrimitiveHeadLength ||
         id == kPrimitiveHoleRadius || id == kPrimitiveTopWidth ||
         id == kPrimitiveSkew || id == kPrimitiveSeed ||
         id == kPrimitiveMaterialDisplacementScale || id == kPrimitiveMaterialDisplacementMidlevel ||
         id == kPrimitiveGridXSegments || id == kPrimitiveGridYSegments ||
         id == kPrimitiveGridSpacingX || id == kPrimitiveGridSpacingY ||
         id == kPrimitiveGridRandomOffsetX || id == kPrimitiveGridRandomOffsetY ||
         id == kPrimitiveGridRandomScale || id == kPrimitiveGridRandomScaleBias ||
         id == kPrimitiveGridRandomRotation || id == kBaseStrokeWidth;
}

bool transform_property(std::string_view id) noexcept {
  return id == kTransformPositionX || id == kTransformPositionY ||
         id == kTransformRotation || id == kTransformScaleX ||
         id == kTransformScaleY || id == kTransformOriginX ||
         id == kTransformOriginY;
}

bool base_appearance_property(std::string_view id) noexcept {
  return id == kBaseFillColor || id == kBaseStrokeColor ||
         id == kBaseStrokeWidth || id == kBaseStrokeCap;
}

double edited_number(double old_value, double value,
                     PropertyEditMode mode) noexcept {
  if (mode == PropertyEditMode::add)
    return old_value + value;
  if (mode == PropertyEditMode::multiply)
    return old_value * value;
  return value;
}

// A Blend or Text Draw Order Seed edit; nullopt unless it lands on an in-range integer.
std::optional<std::uint32_t> edited_draw_order_seed(std::uint32_t old_value, const PropertyEdit& edit) noexcept {
  const auto* value = std::get_if<double>(&edit.value);
  if (!value || !is_finite(*value)) return std::nullopt;
  const double next = edited_number(static_cast<double>(old_value), *value, edit.mode);
  if (!is_finite(next) || next < 0.0 || next > static_cast<double>(kGeneratedDrawOrderSeedMaximum) ||
      std::floor(next) != next) return std::nullopt;
  return static_cast<std::uint32_t>(next);
}

bool rich_text_property(std::string_view id) noexcept {
  return id == kTextFontFamily || id == kTextFontStyle ||
         id == kTextFontWeight || id == kTextFontStretch || id == kTextSize ||
         id == kBaseFillColor;
}

const TextStyleOverride *text_style_at(const TextIntent &text,
                                       std::size_t byte) noexcept {
  const auto found =
      std::ranges::find_if(text.spans, [&](const TextSpan &span) {
        return span.start <= byte && byte < span.end;
      });
  return found == text.spans.end() ? nullptr : &found->style;
}

// `fill` is the text's base fill: a range colored with it follows later fill edits.
ActionResult apply_rich_text_edit(TextIntent &text, Color fill, std::size_t start,
                                  std::size_t end, const PropertyEdit &edit) {
  std::vector<std::size_t> boundaries{start, end};
  for (const auto &span : text.spans) {
    if (span.end > start && span.start < end) {
      boundaries.push_back(std::max(start, span.start));
      boundaries.push_back(std::min(end, span.end));
    }
  }
  std::ranges::sort(boundaries);
  boundaries.erase(std::unique(boundaries.begin(), boundaries.end()),
                   boundaries.end());
  for (std::size_t index = 1; index < boundaries.size(); ++index) {
    const auto segment_start = boundaries[index - 1];
    const auto segment_end = boundaries[index];
    if (segment_start == segment_end)
      continue;
    const auto *existing = text_style_at(text, segment_start);
    TextStyleOverride patch;
    if (edit.id == kTextFontFamily || edit.id == kTextFontStyle) {
      const auto *value = std::get_if<std::string>(&edit.value);
      if (!value || value->empty())
        return failure("font family/style requires text");
      auto font = existing && existing->font ? existing->font->resolve(text.font) : text.font;
      (edit.id == kTextFontFamily ? font.family : font.style) = *value;
      patch.font = std::move(font);
    } else if (edit.id == kTextFontWeight || edit.id == kTextFontStretch) {
      const auto *value = std::get_if<double>(&edit.value);
      if (!value || !is_finite(*value))
        return failure(edit.id + " requires a finite numeric value");
      auto font = existing && existing->font ? existing->font->resolve(text.font) : text.font;
      const double current =
          edit.id == kTextFontWeight ? font.weight : font.stretch;
      const double next = edited_number(current, *value, edit.mode);
      if (next < 1.0 || next > 1000.0)
        return failure("font axis must be 1..1000");
      if (edit.id == kTextFontWeight) font.weight = next;
      else font.stretch = static_cast<std::uint16_t>(std::round(next));
      patch.font = std::move(font);
    } else if (edit.id == kTextSize) {
      const auto *value = std::get_if<double>(&edit.value);
      if (!value || !is_finite(*value))
        return failure("text.size requires a finite numeric value");
      const double current =
          existing && existing->size ? *existing->size : text.size;
      const double next = edited_number(current, *value, edit.mode);
      if (!is_finite(next) || next < 0.0)
        return failure("text size must be non-negative");
      patch.size = next;
    } else if (edit.id == kBaseFillColor) {
      const auto *value = std::get_if<Color>(&edit.value);
      if (!value)
        return failure("fill color requires a color value");
      patch.color = *value;
    }
    if (!apply_text_style(text, segment_start, segment_end, std::move(patch))) {
      return failure("rich text selection edit failed");
    }
  }
  if (edit.id == kBaseFillColor) {
    for (auto& span : text.spans)
      if (span.style.color == fill) span.style.color.reset();
    text.spans = normalize_text_spans(std::move(text.spans), text);
  }
  return success();
}

#include "node_noise_animation_edit.inc"
#include "deformer_numeric_edit.inc"
#include "transform_prefix_property_edit.inc"
#include "property_animation_edit.inc"

// Streamed drags of plain objects edit only TransformIntent. Stage intent
// copies and let replace_parameter_batch validate before mutating, so a large
// document is not copied per drag step. Keys, locks, other object kinds and
// overflow return false untouched so the general candidate path handles them.
template <class Eligible>
bool commit_plain_transform_edits(Document& document, const std::vector<PropertyEdit>& edits,
                                  const std::vector<Uuid>& targets, bool auto_key,
                                  Eligible&& eligible) {
  if (targets.empty() || !std::ranges::all_of(edits, [](const PropertyEdit& edit) {
        const auto* value = std::get_if<double>(&edit.value);
        return transform_property(edit.id) && value && is_finite(*value);
      })) return false;
  for (const auto& edit : edits)
    if (eligible(edit.id, targets).size() != targets.size()) return false;
  std::unordered_set<std::string> seen;
  ObjectIntentBatch batch;
  for (const auto& id : targets) {
    const bool plain = document.find_group(id) ||
        document.find_text(id) || document.find_instance(id) || document.find_boolean(id) ||
        document.find_blend(id) || document.find_primitive(id) || document.find_path(id) || document.masks.find(id);
    if (!plain || !seen.insert(id.text()).second ||
        document.effective_lock(id, LockScope::transform)) return false;
    for (const auto& edit : edits)
      if (generic_property_keyed(document, id, edit.id, auto_key)) return false;
    bool finite = true;
    (void)batch.add_object(document, id, [&](TransformIntent& transform) {
      for (const auto& edit : edits) {
        double* target = edit.id == kTransformPositionX   ? &transform.position.x
                       : edit.id == kTransformPositionY   ? &transform.position.y
                       : edit.id == kTransformRotation    ? &transform.rotation
                       : edit.id == kTransformScaleX      ? &transform.scale.x
                       : edit.id == kTransformScaleY      ? &transform.scale.y
                       : edit.id == kTransformOriginX     ? &transform.origin.x
                                                          : &transform.origin.y;
        *target = edited_number(*target, std::get<double>(edit.value), edit.mode);
        finite = finite && is_finite(*target);
      }
      transform.affine.reset();
    });
    if (!finite) return false;
  }
  return std::move(batch).commit(document);
}
} // namespace

ActionResult EditorCore::apply_edits(const std::vector<PropertyEdit> &edits,
                                 const std::vector<Uuid> &targets,
                                 const std::vector<std::vector<Uuid>>* per_edit_targets,
                                 const std::vector<PathIntent>* path_shapes) {
  if (per_edit_targets && per_edit_targets->size() != edits.size())
    return failure("Mismatched property edit targets");
  // With a layer selected, the whole edit is refused if any target cannot go into it.
  for (std::size_t index = 0; index < edits.size(); ++index)
    for (const auto& target : per_edit_targets ? (*per_edit_targets)[index] : targets) {
      auto refusal = selected_layer_edit_refusal(session_.document, target, edits[index].id, timeline_.current_frame);
      if (!refusal.empty()) return {false, std::move(refusal)};
    }
  if (edits.empty())
    return failure("property edit is empty");
  // Inspector resets and live previews obey the same branch protection as
  // direct manipulation. Ignore locked objects that are ineligible for every
  // requested property; reject the whole edit before publishing any change.
  for (const auto& target : targets) {
    if (!session_.document.effective_lock(target, LockScope::full_branch)) continue;
    for (const auto& edit : edits)
      if (!eligible_targets(edit.id, {target}).empty())
        return failure("an eligible object belongs to a locked branch");
  }
  if (layer_3d_export_edits(edits))
    return apply_layer_3d_export_edits(*this, edits, targets, per_edit_targets);
  if (std::ranges::any_of(edits, [](const PropertyEdit& edit) { return layer_3d_export_property(edit.id); }))
    return failure("Edit 3D Layer export settings on their own");
  if (solid_property_edits(edits))
    return apply_solid_property_edits(*this, edits, targets, per_edit_targets);
  if (!path_shapes && std::ranges::any_of(edits, [](const PropertyEdit& edit) {
        return solid_property_edits({edit});
      })) {
    // Keep each family's native validation and animation path. The caller owns
    // the single history entry; a failed group restores the entire mixed batch.
    const auto before = snapshot();
    for (std::size_t first = 0; first < edits.size();) {
      const bool solid = solid_property_edits({edits[first]});
      auto last = first + 1;
      while (last < edits.size() && solid_property_edits({edits[last]}) == solid) {
        ++last;
      }
      const std::vector<PropertyEdit> group(edits.begin() + std::ptrdiff_t(first),
                                            edits.begin() + std::ptrdiff_t(last));
      std::vector<std::vector<Uuid>> group_targets;
      if (per_edit_targets) {
        group_targets.assign(per_edit_targets->begin() + std::ptrdiff_t(first),
                             per_edit_targets->begin() + std::ptrdiff_t(last));
      }
      const auto result = apply_edits(group, targets, per_edit_targets ? &group_targets : nullptr);
      if (!result.ok) {
        restore(before);
        return result;
      }
      first = last;
    }
    return success();
  }
  // Shared color gestures must publish one invalidation containing every owner.
  // Applying one appearance command per owner overwrites the previous owner's
  // change record and leaves retained canvas colors stale in heterogeneous edits.
  if (edits.size() == 1 &&
      (edits.front().id == kBaseFillColor || edits.front().id == kBaseStrokeColor) &&
      !(session_.text_edit && session_.text_edit->selection_start() < session_.text_edit->selection_end())) {
    const auto& edit = edits.front();
    const auto* color = std::get_if<Color>(&edit.value);
    if (!color || !valid_color(*color)) return failure("appearance requires a finite color");
    const auto eligible = eligible_targets(edit.id, targets);
    if (eligible.empty()) return failure("color is absent from all selected targets");
    const auto kind = edit.id == kBaseFillColor ? AppearanceEntryKind::fill : AppearanceEntryKind::stroke;
    std::vector<AppearanceEntrySelection> selections;
    bool unchanged = true;
    for (const auto& id : eligible) {
      const auto* owner_appearance = session_.document.appearance.appearance_of(id);
      if (!owner_appearance) return failure("base appearance is absent");
      const auto entry = std::ranges::find(owner_appearance->base_entries, kind, &AppearanceEntry::kind);
      if (entry == owner_appearance->base_entries.end()) return failure("base appearance entry is absent");
      selections.push_back({{AppearanceOwnerKind::base, id}, entry->id});
      unchanged &= entry->color == *color;
    }
    if (unchanged) return success();
    Document candidate = session_.document;
    AppearanceProperties appearance_properties; appearance_properties.color = *color;
    if (!candidate.appearance.set_appearance_properties(selections, appearance_properties))
      return failure("shared color edit failed atomically");
    session_.document = std::move(candidate);
    evaluate();
    return success();
  }
  // The Boolean Top Fill switch is its first base fill's Enabled state.
  const bool has_base_appearance_edits = std::ranges::any_of(edits, [](const PropertyEdit &edit) {
    return base_appearance_property(edit.id) || edit.id == kBooleanBaseFillEnabled;
  });
  if (!per_edit_targets && commit_plain_transform_edits(session_.document, edits, targets, timeline_.auto_key,
          [this](std::string_view id, const std::vector<Uuid>& ids) { return eligible_targets(id, ids); })) {
    evaluate();
    return success();
  }
  Document candidate = session_.document;
  std::unordered_set<std::string> changed_ids;
  if (path_shapes) {
    if (!session_.transaction) return failure("Curve resize requires an active transaction");
    candidate = session_.transaction->before.document;
    auto& sampled = session_.transaction->sampled_before;
    if (!sampled || sampled->first != timeline_.current_frame)
      sampled.emplace(timeline_.current_frame, sampled_document_at_frame(candidate,
          timeline_.current_frame, candidate.mutation_revision(), {}));
    for (const auto& path : *path_shapes) {
      if (!replace_animated_path(candidate, sampled->second, path, timeline_.auto_key,
              timeline_.current_frame, timeline.active_timeline().playback_start, timeline_.default_interpolation))
        return failure("Shared Curve shape resize failed");
      changed_ids.insert(path.id.text());
    }
  }
  std::vector<NodeNoiseEdit> noise_edits;
  std::vector<NodeNoiseEdit> prefix_edits;
  std::vector<AnimationSample> blend_keys;
  std::vector<AnimationSample> primitive_keys;
  // Connected child Bone pivots follow a rest Length edit, including their x keys.
  std::vector<std::pair<Uuid, double>> bone_pivot_shifts;
  std::size_t generic_key_count{};
  std::vector<Uuid> rope_edits,fluid_edits;
  std::vector<AnimationSample> typography_keys;
  std::vector<AnimationTrack> typography_inherited_tracks;
  const bool reference_edits = std::ranges::any_of(edits, [](const auto& edit) {
    return procedural_reference_property(edit.id);
  });
  auto typography_typing = session_.text_edit ? std::optional{session_.text_edit->typing} : std::nullopt;
  const auto publish=[&](Document& next) {
    for (const auto& track : typography_inherited_tracks)
      if (!next.paste_animation_track(track, {track.owner, track.property})) return false;
    for (const auto& key : typography_keys) if (!next.upsert_animation_key(
        key.owner, key.property, timeline_.current_frame, key.value, timeline_.default_interpolation)) return false;
    for (const auto& edit : prefix_edits) if (edit.keyed && !next.upsert_animation_key(
        edit.sample.owner, edit.sample.property, timeline_.current_frame, edit.sample.value, timeline_.default_interpolation)) return false;
    for(const auto& edit:noise_edits) if(edit.keyed && !next.upsert_animation_key(
        edit.sample.owner,edit.sample.property,timeline_.current_frame,edit.sample.value,timeline_.default_interpolation)) return false;
    for (const auto& key : blend_keys) {
      auto interpolation = AnimationInterpolation::step;
      if (key.property == kBooleanPunchDirection) {
        // Punch Direction is a numeric angle: it interpolates, and an edit at an
        // existing key keeps that key's interpolation (CORE-014).
        interpolation = timeline_.default_interpolation;
        if (const auto* track = next.find_container_animation_track(key.owner, key.property)) {
          const double frame = timeline_.current_frame;
          const auto existing = std::ranges::find(track->keys, frame, &AnimationKey::frame);
          if (existing != track->keys.end()) interpolation = existing->interpolation;
        }
      }
      if (!next.upsert_animation_key(key.owner, key.property, timeline_.current_frame, key.value, interpolation))
        return false;
    }
    for (const auto& key : primitive_keys) if (!next.upsert_animation_key(
        key.owner, key.property, timeline_.current_frame, key.value, timeline_.default_interpolation)) return false;
    for (const auto& [child, delta] : bone_pivot_shifts)
      if (const auto* track = next.find_container_animation_track(child, kTransformPositionX))
        for (const auto& key : track->keys)
          if (const auto* x = std::get_if<double>(&key.value); !x || !next.upsert_stored_animation_key(
                  track->id, key.frame, *x + delta, key.interpolation, key.id)) return false;
    if (reference_edits && !next.finite()) return false;
    if(noise_edits.empty() && blend_keys.empty() && prefix_edits.empty() &&
       primitive_keys.empty() && typography_keys.empty() && bone_pivot_shifts.empty()) session_.document=std::move(next);
    else {
      std::vector<Uuid> owners; for(const auto& id:changed_ids) owners.push_back(Uuid{id});
      publish_component_edit(session_.document,std::move(next),owners);
    }
    if (typography_typing && session_.text_edit) session_.text_edit->typing = std::move(*typography_typing);
    return true;
  };
  for (std::size_t edit_index = 0; edit_index < edits.size(); ++edit_index) {
    const auto& edit = edits[edit_index];
    auto eligible = eligible_targets(edit.id, per_edit_targets ? (*per_edit_targets)[edit_index] : targets);
    if (edit.id == kDeformerTargets) {
      const auto* text_value = std::get_if<std::string>(&edit.value);
      const auto parsed = text_value ? parse_deformer_targets(*text_value) : std::nullopt;
      if (!parsed)
        return failure("deformer.targets requires geometry, material, or "
                       "geometry-and-material");
      if (deformer_targets_material(*parsed)) {
        std::erase_if(eligible, [&](const Uuid& id) {
          const auto* bend = candidate.find_bend(id);
          return !bend || !deformer_has_material_point_map(*bend) ||
              (bend->kind == DeformerKind::spline &&
               (!bend->spline || !is_curve_reference_source(candidate, *bend->spline)));
        });
      }
    }
    if (eligible.empty())
      return failure(edit.id == kDeformerTargets
          ? "No selected deformer supports that material target"
          : "property is absent from all selected targets: " + edit.id);
    for (const auto &id : eligible) {
      changed_ids.insert(id.text());
      if (candidate.effective_lock(id, LockScope::transform) &&
          (transform_property(edit.id) || spatial_property(edit.id))) {
        return failure("transform is locked");
      }
      std::optional<Document> keyed_base;
      if (!(tools_.rig_setup_mode && bone_of(candidate, id)) && generic_property_keyed(candidate, id, edit.id, timeline_.auto_key)) {
        if (!animation_component_editable(candidate, {id, edit.id}))
          return failure("Animated property is locked");
        keyed_base = candidate;
        // Run the existing setter and validation on a disposable snapshot. Only
        // this channel is sampled, so unrelated animated companions stay authored.
        auto current = animation_base_value(
            candidate.find_container_animation_track(id, edit.id) ? session.evaluated_document() : candidate,
            id, edit.id);
        for (const auto& prior : primitive_keys)
          if (prior.owner == id && prior.property == edit.id) current = prior.value;
        if (!current) return failure("Animated property has no base value");
        apply_animation_samples(candidate, {{{}, id, edit.id, *current}},
                                candidate.mutation_revision(), {id});
      }
      if (procedural_reference_target(candidate, id, edit.id)) {
        const auto* value = std::get_if<std::string>(&edit.value);
        if (!value || !valid_procedural_reference(candidate, id, edit.id, *value))
          return failure("Source reference is invalid: " + edit.id);
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          if (!animation_component_editable(candidate, {id, edit.id}))
            return failure("Source reference animation is locked");
          primitive_keys.push_back({{}, id, edit.id, *value});
          continue;
        }
      }
      if (auto current = procedural_animation_base(candidate, id, edit.id)) {
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          if (!animation_component_editable(candidate, {id, edit.id}))
            return failure("Procedural parameter animation is locked");
          if (track) if (auto sampled = procedural_animation_base(session.evaluated_document(), id, edit.id)) current = sampled;
          for (const auto& prior : primitive_keys)
            if (prior.owner == id && prior.property == edit.id) current = prior.value;
          const auto next = edited_procedural_animation_value(*current, edit, candidate, session, id, primitive_keys);
          if (!next || !valid_procedural_animation_value(candidate, id, edit.id, *next))
            return failure("Procedural animation value is invalid: " + edit.id);
          primitive_keys.push_back({{}, id, edit.id, *next});
          continue;
        }
      }
      if (spatial_property(edit.id)) {
#include "camera_property_edit.inc"
      } else if (bone_property(edit.id) || edit.id == kBoneLength) {
#include "bone_property_edit.inc"
      } else if (edit.id.starts_with("fluid.")) {
        if(candidate.effective_lock(id,LockScope::full_branch)||candidate.effective_lock(id,LockScope::transform))return failure("Fluid tag is locked");
        const auto* base=candidate.physics.fluid(id);if(!base)return failure("Select a FLIP Fluid tag");
        auto replacement=*base;
        if(edit.id=="fluid.source") {
          const auto* value=std::get_if<std::string>(&edit.value);
          if(!value||!valid_procedural_reference(candidate,id,edit.id,*value))return failure("Choose a point source in the same artboard");
          replacement.source=value->empty()?std::nullopt:std::optional{Uuid{*value}};
        } else {
          const auto current=procedural_animation_base(replacement,edit.id);
          const auto next=current?edited_procedural_animation_value(*current,edit):std::nullopt;
          if(!next||!apply_procedural_animation_value(replacement,edit.id,*next))return failure("Invalid fluid property");
        }
        if(!candidate.physics.set_fluid(replacement))return failure("Cannot update FLIP Fluid");
        fluid_edits.push_back(id);
      } else if (edit.id.starts_with(kSliceExtendPrefix) || edit.id.starts_with(kFitCurvePrefix) ||
                 edit.id.starts_with(kRigBindingPrefix)) {
        const auto* base = candidate.find_bend(id);
        if (!base) return failure("Select a deformer");
        auto replacement = *base;
        if (edit.id == kSliceExtendCutters || edit.id == kFitCurveBoundary) {
          const auto* value = std::get_if<std::string>(&edit.value);
          if (!value || !valid_procedural_reference(candidate, id, edit.id, *value))
            return failure("Choose a supported reference object");
          (edit.id == kFitCurveBoundary ? replacement.fit_curve.boundary : replacement.slice_extend.cutters) =
              value->empty() ? std::nullopt : std::optional{Uuid{*value}};
        } else {
          const auto current = procedural_animation_base(replacement, edit.id);
          const auto next = current ? edited_procedural_animation_value(*current, edit) : std::nullopt;
          if (!next || !apply_procedural_animation_value(replacement, edit.id, *next))
            return failure("Invalid deformer value");
        }
        if (!candidate.replace_bend(id, std::move(replacement))) return failure("Deformer edit rejected");
      } else if (edit.id == kRopeStretchiness) {
        const auto* value=std::get_if<double>(&edit.value);
        if (!value || !std::isfinite(*value) || *value<0 || *value>100)
          return failure("Stretchiness requires a percentage from 0 to 100");
        if (candidate.effective_lock(id,LockScope::full_branch) || candidate.effective_lock(id,LockScope::transform))
          return failure("Rope is locked");
        const auto* track=session_.document.find_container_animation_track(id,edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          if (!animation_component_editable(candidate,{id,edit.id})) return failure("Rope is locked");
          primitive_keys.push_back({{},id,edit.id,*value});
        } else {
          auto rope=*candidate.physics.rope(id);rope.stretchiness=*value;
          if (!candidate.physics.set_rope(rope)) return failure("Invalid Rope stretchiness");
          rope_edits.push_back(id);
        }
      } else if (is_layout_property(edit.id)) {
#include "layout_property_edit.inc"
      } else if (edit.id == kNodeGuide) {  // GAME-034: the Guide role (static, never keyed)
        const auto* value = std::get_if<bool>(&edit.value);
        if (!value) return failure("Guide requires a Boolean");
        if (candidate.effective_lock(id, LockScope::full_branch)) return failure("Guide edit failed: object is locked");
        (void)candidate.set_guide({id}, *value);  // false when it already had the value
      } else if (edit.id == kNodeDrawOrder) {  // GAME-035 (character_draw_order.hpp)
        const auto* value = std::get_if<double>(&edit.value);
        const auto* object = candidate.object_of(id);
        const double number = value && object ? std::round(edited_number(object->draw_order, *value, edit.mode)) : 0.0;
        if (!value || !object || !std::isfinite(number) || number < kDrawOrderMinimum || number > kDrawOrderMaximum)
          return failure("Draw Order requires a whole number from -99 to 99");
        if (!animation_component_editable(candidate, {id, edit.id})) return failure("Draw Order: the object is locked");
        candidate.mutable_object_of(id)->draw_order = static_cast<std::int32_t>(number);
      } else if (edit.id == kNodeClipChildren || edit.id == kNodeIgnoreClip) {
        std::optional<bool> clip;
        std::optional<IgnoreClip> ignore;
        if (edit.id == kNodeClipChildren) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Clip children requires a Boolean");
          clip = *value;
        } else {
          const auto* value = std::get_if<std::string>(&edit.value);
          ignore = value ? parse_ignore_clip(*value) : std::nullopt;
          if (!ignore) return failure("Ignore clip requires off, immediate-parent or all-ancestors");
        }
        if (!candidate.set_object_clipping(id, clip, ignore))
          return failure("Clipping edit failed: object is locked or incompatible");
      } else if (edit.id == kNodeOpacity || edit.id == kNodeBlendMode) {
        std::optional<double> opacity;
        std::optional<BlendMode> blend;
        if (edit.id == kNodeOpacity) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value) return failure("Opacity requires a number");
          opacity = *value;
        } else {
          const auto* value = std::get_if<std::string>(&edit.value);
          blend = value ? parse_blend_mode(*value) : std::nullopt;
          if (!blend) return failure("Blend mode requires a known mode name");
          if (!supports_object_blend_mode(candidate, id, *blend))
            return failure("This object does not support the requested blend mode");
        }
        const auto* object = candidate.object_of(id);
        const bool unchanged = object && (opacity ? object->opacity == *opacity
                                                  : object->blend_mode == *blend);
        if (!unchanged && !candidate.set_object_compositing({id}, opacity, blend))
          return failure("Compositing edit failed: object is locked or the value is invalid");
      } else if (edit.id == kGeometryOutput || edit.id.starts_with(kGeneratedOutputPrefix)) {
        const auto* object = candidate.object_of(id);
        auto selections = object->selection_outputs;
        auto geometry = object->geometry_output;
        AnimationValue value;
        if (edit.id == kGeometryOutput) {
          const auto* text_value = std::get_if<std::string>(&edit.value);
          const auto parsed = text_value ? parse_geometry_output(*text_value) : std::nullopt;
          if (!parsed) return failure("Geometry output requires curves or points-only");
          geometry = *parsed;
          value = *text_value;
        } else {
          const auto* enabled = std::get_if<bool>(&edit.value);
          auto* setting = generated_selection_value(selections, edit.id);
          if (!enabled || !setting) return failure("Selection output requires a boolean");
          *setting = *enabled;
          value = *enabled;
        }
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          if (!animation_component_editable(candidate, {id, edit.id}))
            return failure("Output animation is locked");
          blend_keys.push_back({{}, id, edit.id, std::move(value)});
        } else if (!candidate.set_object_output(id, selections, geometry))
          return failure("Output edit failed atomically");
      } else if (edit.id == "clip.gain" || edit.id == "clip.mute") {
        const auto* source = candidate.raster.find_image(id);
        if (!source || !has_audio_stream(*source) || !source->video->editorial) return failure("Select a clip with audio");
        auto image = *source;
        if (edit.id == "clip.gain") {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value) return failure("Audio Gain requires a number");
          image.video->editorial->gain = edited_number(image.video->editorial->gain, *value, edit.mode);
        } else {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Mute requires a Boolean");
          image.video->editorial->muted = *value;
        }
        if (!candidate.raster.replace_image(id, image)) return failure("Audio Gain must be between 0 and 4");
      } else if (is_video_retime_property(edit.id)) {
#include "video_retime_property_edit.inc"
      } else if (edit.id.starts_with("video.")) {
        const auto* source = candidate.raster.find_image(id);
        const auto* value = std::get_if<double>(&edit.value);
        if (!source || !source->video || !value || !is_finite(*value)) return failure("Invalid clip timing");
        auto image = *source;
        auto* parameter = video_timing_parameter(*image.video, edit.id);
        if (!parameter) return failure("Unknown clip timing field");
        *parameter = edited_number(*parameter, *value, edit.mode);
        if (!candidate.raster.replace_image(id, image)) return failure("Source In must precede Source Out within the recording");
      } else if (edit.id.starts_with(kTransformPrefix)) {
        if (!stage_transform_prefix_edit(candidate, session, id, edit, timeline_.auto_key, prefix_edits))
          return failure("Transform prefix edit rejected: missing channel, lock or nonfinite value");
      } else if(edit.id.starts_with("scalar_noise.")) {
        if(!stage_node_noise_edit(candidate,session.evaluated_document(),id,edit,timeline_.auto_key,noise_edits))
          return failure("Noise edit rejected: check values, locks and coupled Output/Metric keys");
      } else if (edit.id == kSpirographAlignment) {
        const auto* text_value = std::get_if<std::string>(&edit.value);
        const auto parsed_alignment = text_value ? parse_spirograph_alignment(*text_value) : std::nullopt;
        const auto* bend = candidate.find_bend(id);
        if (!parsed_alignment || !bend || !animation_component_editable(candidate, {id, edit.id}))
          return failure("Spirograph alignment requires a valid mode and an unlocked owner");
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          blend_keys.push_back({{}, id, edit.id, *text_value});
        } else {
          auto replacement = *bend; replacement.spirograph.alignment = *parsed_alignment;
          if (!candidate.replace_bend(id, std::move(replacement)))
            return failure("Spirograph alignment edit failed atomically");
        }
      } else if (edit.id == kWaveWaveform || edit.id == kWaveBias) {
        const auto* text_value = std::get_if<std::string>(&edit.value);
        const auto waveform = text_value && edit.id == kWaveWaveform ? parse_wave_waveform(*text_value) : std::nullopt;
        const auto bias = text_value && edit.id == kWaveBias ? parse_wave_bias(*text_value) : std::nullopt;
        const auto* bend = candidate.find_bend(id);
        if ((!waveform && !bias) || !bend || bend->kind != DeformerKind::wave ||
            !animation_component_editable(candidate, {id, edit.id}))
          return failure("Wave profile edit requires a valid choice on an unlocked Wave");
        if (waveform == WaveWaveform::loop && deformer_targets_material(bend->targets))
          return failure("Loop cannot target Material; set Affects to Geometry first");
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          blend_keys.push_back({{}, id, edit.id, *text_value});
        } else {
          auto replacement = *bend;
          if (waveform) replacement.wave.waveform = *waveform;
          if (bias) replacement.wave.bias = *bias;
          if (!candidate.replace_bend(id, std::move(replacement)))
            return failure("Wave profile edit failed atomically");
        }
      } else if (edit.id == kSpirographRotatingPen || edit.id == kGridSnapFuse ||
                  edit.id == kCurlConnectedNetwork || edit.id == kWaveWholeCycles) {
        const auto* value = std::get_if<bool>(&edit.value);
        const auto* bend = candidate.find_bend(id);
        if (!value || !bend || !animation_component_editable(candidate, {id, edit.id}))
          return failure("Deformer switch requires a boolean and an unlocked owner");
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        if (track ? track->enabled : timeline_.auto_key) {
          blend_keys.push_back({{}, id, edit.id, *value});
        } else {
          auto replacement = *bend;
          if (edit.id == kGridSnapFuse) replacement.grid_snap_fuse = *value;
          else if (edit.id == kCurlConnectedNetwork) replacement.curl_connected_network = *value;
          else if (edit.id == kWaveWholeCycles) replacement.wave.whole_cycles = *value;
          else replacement.spirograph.rotating_pen = *value;
          if (!candidate.replace_bend(id, std::move(replacement)))
            return failure("Deformer switch edit failed atomically");
        }
      } else if(edit.id.starts_with("radial.") || edit.id.starts_with(kMobiusPrefix) ||
                 edit.id.starts_with(kJuliaPrefix) || edit.id.starts_with(kSpirographPrefix) ||
                    edit.id == kWaveSkew || edit.id == kWaveRoundness || edit.id == kWaveFullness ||
                    edit.id.starts_with(kGridSnapPrefix) || edit.id.starts_with(kInflatePrefix) ||
                    edit.id.starts_with(kAngleSnapPrefix) ||
                    edit.id == kStrokeWidthScale || edit.id == kCurlAmount) {
        if(!stage_deformer_numeric_edit(candidate,session,id,edit,timeline_.auto_key,noise_edits))
          return failure("Deformer edit rejected: check the value and owner locks");
      } else
#include "effector_field_property_edit.inc"
      else if (base_appearance_property(edit.id) &&
               !(session_.text_edit && session_.text_edit->owner == id &&
                 session_.text_edit->selection_start() < session_.text_edit->selection_end())) {
        const auto *owner_appearance = candidate.appearance.appearance_of(id);
        const auto kind = edit.id == kBaseFillColor
            ? AppearanceEntryKind::fill : AppearanceEntryKind::stroke;
        const auto found = owner_appearance
            ? std::ranges::find_if(
                  owner_appearance->base_entries,
                  [kind](const AppearanceEntry &entry) { return entry.kind == kind; })
            : std::vector<AppearanceEntry>::const_iterator{};
        if (!owner_appearance || found == owner_appearance->base_entries.end())
          return failure("base appearance entry is absent");
        AppearanceProperties appearance_properties;
        if (edit.id == kBaseFillColor || edit.id == kBaseStrokeColor) {
          const auto *value = std::get_if<Color>(&edit.value);
          if (!value) return failure("appearance color requires a color value");
          appearance_properties.color = *value;
        } else if (edit.id == kBaseStrokeWidth) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("stroke width must be finite");
          const double width = edited_number(found->stroke_width, *value, edit.mode);
          if (!is_finite(width) || width < 0.0)
            return failure("stroke width must be a finite non-negative number");
          appearance_properties.stroke_width = width;
        } else {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto cap = value ? parse_stroke_cap(*value) : std::nullopt;
          if (!cap) return failure("stroke cap must be butt, round, or square");
          appearance_properties.stroke_cap = *cap;
        }
        const AppearanceEntrySelection selection{
            {AppearanceOwnerKind::base, id}, found->id};
        if (!candidate.appearance.set_appearance_properties({selection}, appearance_properties)) {
          const auto *entries = candidate.appearance.appearance_entries(selection.target);
          const auto current = entries
              ? std::ranges::find(*entries, selection.entry, &AppearanceEntry::id)
              : std::vector<AppearanceEntry>::const_iterator{};
          const bool unchanged = entries && current != entries->end() &&
              (!appearance_properties.color || current->color == *appearance_properties.color) &&
              (!appearance_properties.stroke_width ||
               current->stroke_width == *appearance_properties.stroke_width) &&
              (!appearance_properties.stroke_cap || current->stroke_cap == *appearance_properties.stroke_cap);
          if (!unchanged) return failure("base appearance edit failed atomically");
        }
      }
#include "point_source_property_edit.inc"
#include "image_property_edit.inc"
#include "physics_force_property_edit.inc"
#include "property_editor_node_edits.inc"
      if (keyed_base) {
        const auto value = animation_base_value(candidate, id, edit.id);
        if (!value) return failure("Animated property edit has no typed value");
        candidate = std::move(*keyed_base);
        primitive_keys.push_back({{}, id, edit.id, *value});
        ++generic_key_count;
      }
    }
  }
  if (has_base_appearance_edits) {
    if(!publish(candidate)) return failure("Noise keys failed atomically");
    evaluate();
    return success(generic_key_count ? std::to_string(generic_key_count) + " eligible target(s) keyed" : std::string{});
  }
  std::string camera_error;
  if (!valid_camera_scene(candidate, &camera_error)) return failure(camera_error);
  ObjectIntentBatch batch;
  for (const auto& value : changed_ids) {
    const Uuid id{value}; // A linked face may edit its shared assembly driver.
    if (const auto* force = candidate.physics.find_physics_force(id)) batch.add(*force);
    else batch.add_object(candidate, id);
  }
  // replace_parameter_batch validates everything before mutating, so when no
  // later step can fail it commits in place without another Document copy.
  if (!path_shapes && rope_edits.empty() && fluid_edits.empty() && !reference_edits &&
      typography_inherited_tracks.empty() && typography_keys.empty() && prefix_edits.empty() &&
      noise_edits.empty() && blend_keys.empty() && primitive_keys.empty() && bone_pivot_shifts.empty()) {
    if (!std::move(batch).commit(session_.document)) return failure("parameter edit failed atomically");
    if (typography_typing && session_.text_edit) session_.text_edit->typing = std::move(*typography_typing);
    evaluate();
    return success();
  }
  Document committed = session_.document;
  if (!std::move(batch).commit(committed)) {
    return failure("parameter edit failed atomically");
  }
  // Shared Curve resizes stage their point keys in `candidate`; the batch carries only intents.
  if (path_shapes) {
    const auto staged_path_track = [&](const AnimationTrack& track) {
      return track.property.starts_with(kPathPointAnimationPrefix) &&
          std::ranges::any_of(*path_shapes, [&](const PathIntent& path) { return path.id == track.owner; });
    };
    auto& tracks = committed.mutable_animation_tracks();
    std::erase_if(tracks, staged_path_track);
    for (const auto& track : candidate.base_animation_tracks())
      if (staged_path_track(track)) tracks.push_back(track);
  }
  for (const auto& id : rope_edits)
    if (!committed.physics.set_rope(*candidate.physics.rope(id))) return failure("Rope material edit failed atomically");
  for (const auto& id : fluid_edits)
    if (!committed.physics.set_fluid(*candidate.physics.fluid(id))) return failure("Fluid edit failed atomically");
  if(!publish(committed)) return failure("Noise keys failed atomically");
  evaluate();
  return success(generic_key_count ? std::to_string(generic_key_count) + " eligible target(s) keyed" : std::string{});
}

} // namespace vecto::core
