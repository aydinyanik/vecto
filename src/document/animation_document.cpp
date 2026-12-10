#include "vecto/core/unrendered_objects.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/solid_color.hpp"
#include "layer_3d_document.hpp"
#include "tracking_authored_properties.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/reaction_diffusion.hpp"
#include "vecto/core/speed_integral.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/game_character_skins.hpp"  // GAME-032
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/transform_prefix.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/deformer_noise_profile_animation.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/stroke_width_animation.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/blend_spacing_animation.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/swatch.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <type_traits>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

#include "noise_time_sampling.inc"

#include "animation_color_bindings.inc"
#include "animation_effect_bindings.inc"
#include "animation_color_components.inc"
#include "animation_component_bindings.inc"
#include "animation_constraint_bindings.inc"
constexpr std::int32_t kFrameLimit = 1'000'000'000;

bool valid_frame(double frame) noexcept {
  return std::isfinite(frame) && frame >= -kFrameLimit && frame <= kFrameLimit;
}

bool discrete(AnimationValueType type) noexcept {
  return !continuous_animation_type(type);
}

bool valid_interpolation(AnimationInterpolation value) noexcept {
  return value == AnimationInterpolation::step ||
      value == AnimationInterpolation::linear ||
      value == AnimationInterpolation::spline;
}

bool value_matches(AnimationValueType type, const AnimationValue& value) noexcept {
  switch (type) {
    case AnimationValueType::number: return std::holds_alternative<double>(value);
    case AnimationValueType::integer: return std::holds_alternative<std::int64_t>(value);
    case AnimationValueType::boolean: return std::holds_alternative<bool>(value);
    case AnimationValueType::text: return std::holds_alternative<std::string>(value);
    case AnimationValueType::optional_reference: {
      const auto* id = std::get_if<std::string>(&value);
      return id && (id->empty() || is_uuid_v7(*id));
    }
    case AnimationValueType::reference: {
      const auto* id = std::get_if<std::string>(&value);
      return id && is_uuid_v7(*id);
    }
    case AnimationValueType::color: return std::holds_alternative<Color>(value);
  }
  return false;
}



bool alembic_proxy_owner(const Document& document, const Uuid& owner) noexcept {
  const auto* group = document.find_group(owner);
  return group && group->alembic_proxy;
}

// Writes an accepted sample through its binding; out-of-range numbers clamp when the property does.
bool assign_bound_sample(Document& document, const PropertyBinding& binding,
                         const AnimationSample& sample) {
  const auto& property = *binding.property;
  if (const auto* number = std::get_if<double>(&sample.value); number && property.clamp)
    return assign_bound(binding, document, sample.owner, std::clamp(*number, property.minimum, property.maximum));
  if (const auto* integer = std::get_if<std::int64_t>(&sample.value); integer && property.clamp)
    return assign_bound(binding, document, sample.owner, static_cast<std::int64_t>(
        std::clamp(static_cast<double>(*integer), property.minimum, property.maximum)));
  return assign_bound(binding, document, sample.owner, sample.value);
}

bool apply_bound_sample(Document& document, const PropertyBinding& binding,
                        const AnimationSample& sample) {
  if (!binding.property->accepts(sample.value) ||
      !valid_object_blend_key(document, sample.owner, sample.property, sample.value)) return false;
  return assign_bound_sample(document, binding, sample);
}

bool apply_sample(Document& document, const AnimationSample& sample) noexcept {
  const auto binding = sample.binding ? sample.binding : bind_authored_property(sample.property);
  return binding && apply_bound_sample(document, binding, sample);
}

// Samples the track stored at `index` when its binding still applies to its owner.
void sample_stored_track(const Document& document, std::span<const PropertyBinding> bindings,
                         std::size_t index, double frame, std::vector<AnimationSample>& result) {
  const auto& track = document.base_animation_tracks()[index];
  const auto binding = bindings.empty() ? bind_authored_property(track.property) : bindings[index];
  // Control channels are read by the composer, not applied to a node.
  if (!binding || binding.property->pass == SamplePass::control || alembic_proxy_owner(document, track.owner) || !gltf_proxy_property(document,track.owner,track.property) ||
      bound_type(binding, document, track.owner) != std::optional{track.value_type}) return;
  if (const auto value = sample_track(track, frame, binding.property->sampling_rules()))
    result.push_back({track.id, track.owner, track.property, *value, binding});
}
}  // namespace

bool animation_value_matches(AnimationValueType type, const AnimationValue& value) noexcept {
  return value_matches(type, value);
}

PropertyBinding graph_property_sample_binding(const Document& document, const Uuid& owner, std::string_view property,
                                              const AnimationValue& value, const PropertyBinding& named,
                                              const PropertyBinding& binding) {
  // animatable_property_type, with the caller's binding of the same address.
  const auto type = alembic_proxy_owner(document, owner) || !gltf_proxy_property(document,owner,property) || !named ? std::nullopt : bound_type(named, document, owner);
  if (!type || !finite_animation_value(value) || !value_matches(*type, value) || !valid_color_component_key(property, value) ||
      !valid_constraint_key(document, owner, property, value)) return {};
  const auto& write = binding ? binding : named;
  if (!write || !write.property->accepts(value) || !valid_object_blend_key(document, owner, property, value)) return {};
  return write;
}

bool apply_graph_property_sample(Document& document, const AnimationSample& sample) {
  const auto binding = graph_property_sample_binding(document, sample.owner, sample.property, sample.value,
                                                     bind_authored_property(sample.property), sample.binding);
  return binding && assign_bound_sample(document, binding, sample);
}

bool finite_animation_value(const AnimationValue& value) noexcept {
  if (const auto* number = std::get_if<double>(&value)) return std::isfinite(*number);
  if (const auto* color = std::get_if<Color>(&value)) return valid_color(*color);
  return true;
}

bool animation_value_equal(const AnimationValue& left,
                           const AnimationValue& right) noexcept {
  return left == right;
}

std::vector<AnimationSample> sample_animation_frame(const Document& document,
    double frame,bool evolve_noise,std::vector<AnimationSample>* noise_offsets,
    const std::function<bool(const Uuid&)>& include_owner) {
  const CmykConversionScope cmyk_scope(document);  // ICC-008: CMYK/other key pairs convert.
  std::vector<AnimationSample> result;
  const auto& tracks = document.base_animation_tracks();
  result.reserve(tracks.size());
  // Compiled once per shared track version; bound per track while unavailable.
  const auto bindings = document.animation_track_bindings();
  for (std::size_t index = 0; index < tracks.size(); ++index)
    if (!include_owner || include_owner(tracks[index].owner) || document.surface_materials.find(tracks[index].owner))
      sample_stored_track(document, bindings, index, frame, result);
  compose_animation_layers(document, frame, result, include_owner);
  if(evolve_noise)sample_noise_time(document,frame,result,noise_offsets,include_owner);
  append_swatch_link_samples(document, frame, result, include_owner);
  return result;
}

std::vector<AnimationSample> noise_time_offsets(const Document& document, double frame) {
  const CmykConversionScope cmyk_scope(document);
  const auto& tracks = document.base_animation_tracks();
  const auto bindings = document.animation_track_bindings();
  // A noise signal reads only its own clock samples, so the other tracks stay unsampled.
  std::vector<AnimationSample> samples;
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    if (noise_clock_property(tracks[index].property)) {
      sample_stored_track(document, bindings, index, frame, samples);
    }
  }
  std::vector<AnimationSample> offsets;
  sample_noise_time(document, frame, samples, &offsets, {});
  return offsets;
}

FrameDocument sampled_owners_at_frame(const Document& document, double frame,
                                      std::span<const Uuid> owners) {
  const CmykConversionScope cmyk_scope(document);
  const auto include = [&](const Uuid& owner) { return std::ranges::find(owners, owner) != owners.end(); };
  const auto& tracks = document.base_animation_tracks();
  std::vector<std::size_t> positions;
  bool indexed = true;
  for (const auto& owner : owners) {
    const auto found = document.animation_track_positions(owner);
    if (!found) { indexed = false; break; }
    positions.insert(positions.end(), found->begin(), found->end());
  }
  if (!indexed) {
    positions.clear();
    for (std::size_t index = 0; index < tracks.size(); ++index)
      if (include(tracks[index].owner)) positions.push_back(index);
  }
  // Storage order across owners, as a full frame samples them.
  std::ranges::sort(positions);
  positions.erase(std::ranges::unique(positions).begin(), positions.end());
  std::vector<AnimationSample> samples;
  samples.reserve(positions.size());
  // The compiled bindings come from the same index; without it, bind the few sampled tracks.
  const auto bindings = indexed ? document.animation_track_bindings() : std::span<const PropertyBinding>{};
  for (const auto index : positions) sample_stored_track(document, bindings, index, frame, samples);
  compose_animation_layers(document, frame, samples, include);
  Document sampled = document;
  // Link sources and sample application look tracks up by owner. Without a built index this copy
  // scans for them instead of building one (a scan per lookup costs far less for the few it needs).
  if (!indexed) sampled.animation_track_lookup_.reset(true);
  append_swatch_link_samples(sampled, frame, samples, include);
  apply_animation_samples(sampled, samples, document.mutation_revision(), {owners.begin(), owners.end()});
  return FrameDocument{std::move(sampled)};
}


std::optional<AnimationValueType> animatable_property_type(
    const Document& document, const Uuid& owner,
    std::string_view property) noexcept {
  if (property=="surface_material.name") return {};
  if (alembic_proxy_owner(document, owner) || !gltf_proxy_property(document,owner,property)) return {};
  if (const auto binding = bind_authored_property(property)) return bound_type(binding, document, owner);
  return std::nullopt;
}
std::optional<AnimationValue> animation_base_value(
    const Document& document, const Uuid& owner,
    std::string_view property) noexcept {
  if (const auto binding = bind_authored_property(property)) return bound_value(binding, document, owner);
  return std::nullopt;
}
#include "animation_value_names.inc"

const TimelineIntent& Document::timeline() const noexcept {
  return artboards_.empty() ? timeline_ : artboards_.front().timeline;
}
const TimelineIntent& Document::timeline(const Uuid& artboard) const noexcept {
  const auto* found = find_artboard(artboard);
  return found ? found->timeline : timeline();
}
const std::vector<AnimationTrack>& Document::base_animation_tracks() const noexcept {
  return *animation_tracks_;
}
std::vector<AnimationTrack>& Document::mutable_animation_tracks() {
  animation_track_lookup_.reset(true);
  composed_animation_tracks_.reset();
  if (animation_tracks_.use_count() != 1)
    animation_tracks_ = std::make_shared<std::vector<AnimationTrack>>(*animation_tracks_);
  return *animation_tracks_;
}

#include "animation_track_index.inc"

bool Document::set_timeline(double fps, std::int32_t start,
                            std::int32_t end) noexcept {
  if (artboards_.empty()) return false;
  return set_artboard_timeline(artboards_.front().id, fps, start, end);
}

namespace {
// FX that clamp to, loop within or start their history at the playback range.
bool effect_reads_timeline_boundaries(EffectType type) noexcept {
  switch (type) {
    case EffectType::edge_smoothing: case EffectType::color_simplify:
    case EffectType::ink_lines: case EffectType::auto_gain:
    case EffectType::echo: case EffectType::motion_blur:
    case EffectType::temporal_shift: case EffectType::datamosh:
    case EffectType::organic_flow: case EffectType::ink_bleed:
    case EffectType::reaction_diffusion: case EffectType::lenia:
    case EffectType::video_denoise: case EffectType::deflicker:
    case EffectType::nan_cleanup:
    // Its simulation starts at the playback start.
    case EffectType::rain_drops: return true;
    default: return false;
  }
}

// Range boundaries are transport metadata except for consumers that sample,
// clamp or initialize history from them. Include dormant/keyed consumers too.
bool renders_timeline_boundaries(const Document& document) {
  for (const auto& group : document.groups())
    if (group.composition || group.particles_3d) return true;
  for (const auto& generate : document.generate_modifiers())
    if (generate.kind == GenerateModifierKind::trail ||
        generate.kind == GenerateModifierKind::extend_curve) return true;
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags)
      if (constraint_kind_has_history(tag.kind)) return true;
  // Graph trails keep their own history, including inside reusable node groups.
  const auto graph_history = [](const auto& nodes) {
    return std::ranges::any_of(nodes, [](const auto& node) {
      return node.kind == PropertyGraphNodeKind::modifier && node.native_type == "modifier.generate.trail";
    });
  };
  // Object graphs also compile their FX nodes into the rendered style program.
  const auto range_effect = [](const EffectEntry& effect) { return effect_reads_timeline_boundaries(effect.type); };
  if (document.has_node_graphs())
    for (const auto& owner : graph_objects(document))
      for (const auto& graph : document.object_of(owner)->node_graphs)
        if (graph_history(graph.nodes) || std::ranges::any_of(graph_effects(graph), range_effect)) return true;
  for (const auto& group : document.node_groups()) if (graph_history(group.nodes)) return true;
  for (const auto& style : document.appearance.style_definitions())
    if (std::ranges::any_of(style.effects, range_effect)) return true;
  return false;
}
}

bool Document::set_artboard_timeline(const Uuid& artboard, double fps,
                                     std::int32_t start,
                                     std::int32_t end,
                                     std::optional<double> shutter_angle) noexcept {
  if (shutter_angle && (!std::isfinite(*shutter_angle) || *shutter_angle < 0 || *shutter_angle > 360)) return false;
  if (!std::isfinite(fps) || fps <= 0.0 || fps > 1000.0 ||
      !valid_frame(start) || !valid_frame(end) || start > end)
    return false;
  auto* found = mutable_find<ArtboardIntent>(artboard);
  if (!found || found->locks.contains(LockScope::full_branch)) return false;
  const TimelineIntent next{fps, start, end, shutter_angle.value_or(found->timeline.shutter_angle)};
  if (found->timeline == next) return true;
  const bool rendered = found->timeline.fps != next.fps ||
      found->timeline.shutter_angle != next.shutter_angle || renders_timeline_boundaries(*this);
  found->timeline = next;
  if (found == &artboards_.front()) timeline_ = next;
  // Otherwise keep mutation/history tracking without making physics bakes stale or
  // throwing away frames whose sampled pixels have not changed.
  if (rendered) mark_changed({}, false);
  else record_change({artboard}, false, false, false);
  return true;
}

#include "animation_key_upsert.inc"

#include "animation_track_copy.inc"

bool Document::delete_animation_track(const Uuid& id) noexcept {
  auto& tracks = mutable_animation_tracks_holding(id);
  const auto found = std::ranges::find(tracks, id, &AnimationTrack::id);
  if (found == tracks.end()) return false;
  const Uuid owner = found->owner;
  const auto position = found - tracks.begin();
  auto removed = std::move(*found);
  tracks.erase(found);
  if (!rendering_colors_fit(*this, owner, removed.property)) {  // 3D colors keep their rendering space.
    tracks.insert(tracks.begin() + position, std::move(removed));
    return false;
  }
  drop_unused_animation_layer_references();
  mark_animation_changed({owner}, bool(tracking_channel_of_address(removed.property)));
  return true;
}

bool Document::set_animation_color_hue_route(const Uuid& id, ColorHueRoute route) noexcept {
  if (color_hue_route_name(route).empty()) return false;
  auto& tracks = mutable_animation_tracks_holding(id);
  auto track = std::ranges::find(tracks, id, &AnimationTrack::id);
  if (track == tracks.end() || track->value_type != AnimationValueType::color) return false;
  if (track->color_hue_route == route) return true;
  track->color_hue_route = route;
  mark_changed({track->owner}, false);
  return true;
}

bool Document::set_animation_track_enabled(const Uuid& id, bool enabled) noexcept {
  auto& tracks = mutable_animation_tracks_holding(id);
  auto found = std::ranges::find(tracks, id, &AnimationTrack::id);
  if (found == tracks.end()) return false;
  if (found->enabled == enabled) return true;
  found->enabled = enabled;
  if (!rendering_colors_fit(*this, found->owner, found->property)) { found->enabled = !enabled; return false; }
  if (blend_paint_property(found->property)) mark_paint_changed({found->owner});
  else mark_animation_changed({found->owner}, bool(tracking_channel_of_address(found->property)));
  return true;
}

bool Document::delete_animation_keys(const std::vector<TrackKeyRef>& refs) noexcept {
  if (refs.empty()) return false;
  Document candidate = *this;
  std::vector<Uuid> owners;
  std::vector<Uuid> touched_tracks;
  std::vector<std::pair<Uuid, std::string>> colors;  // Touched 3D color tracks.
  bool tracker_only = true;
  for (const auto& ref : refs) {
    auto track = std::ranges::find(candidate.mutable_animation_tracks_holding(ref.track), ref.track, &AnimationTrack::id);
    if (track == candidate.mutable_animation_tracks_holding(ref.track).end()) return false;
    const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    if (key == track->keys.end()) return false;
    owners.push_back(track->owner);
    touched_tracks.push_back(track->id);
    tracker_only = tracker_only && tracking_channel_of_address(track->property);
    if (!rendering_color_of(track->property).empty()) colors.emplace_back(track->owner, track->property);
    track->keys.erase(key);
  }
  std::ranges::sort(touched_tracks, {}, &Uuid::text);
  touched_tracks.erase(std::unique(touched_tracks.begin(), touched_tracks.end()), touched_tracks.end());
  for (const auto& id : touched_tracks) {
    const auto* track = candidate.find_container_animation_track(id);
    if (!valid_animation_curve_time(*track)) return false;
  }
  for (const auto& [owner, property] : colors)
    if (!rendering_colors_fit(candidate, owner, property)) return false;
  std::ranges::sort(owners, {}, &Uuid::text);
  owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
  *this = std::move(candidate);
  mark_animation_changed(std::move(owners), tracker_only);
  return true;
}

bool Document::move_animation_keys(const std::vector<KeyMove>& moves,
                                   bool duplicate,
                                   std::vector<TrackKeyRef>* output) {
  return move_animation_keys_impl(moves, duplicate, output, true);
}

bool Document::move_animation_keys_impl(const std::vector<KeyMove>& moves,
                                        bool duplicate,
                                        std::vector<TrackKeyRef>* output,
                                        bool validate_curve_time) {
  if (moves.empty()) return false;
  std::map<std::string, std::vector<const KeyMove*>> grouped;
  for (const auto& move : moves) {
    if (!valid_frame(move.frame)) return false;
    grouped[move.key.track.text()].push_back(&move);
  }
  Document candidate = *this;
  std::vector<TrackKeyRef> results;
  std::vector<Uuid> owners;
  std::vector<std::pair<Uuid, std::string>> colors;  // Touched 3D color tracks.
  bool tracker_only = true;
  for (const auto& group : grouped) {
    const auto& track_moves = group.second;
    const auto* source = find_container_animation_track(track_moves.front()->key.track);
    if (!source) return false;
    std::unordered_map<Uuid, const AnimationKey*> source_keys;
    source_keys.reserve(source->keys.size());
    for (const auto& key : source->keys) source_keys.emplace(key.id, &key);
    std::unordered_set<Uuid> selected;
    std::map<double, const AnimationKey*> winners;
    for (const auto* move : track_moves) {
      const auto found = source_keys.find(move->key.key);
      if (found == source_keys.end()) return false;
      const auto* key = found->second;
      selected.insert(key->id);
      auto [winner, inserted] = winners.emplace(move->frame, key);
      if (!inserted && std::tie(winner->second->frame, winner->second->id.text()) <
                           std::tie(key->frame, key->id.text()))
        winner->second = key;
    }
    auto track = std::ranges::find(candidate.mutable_animation_tracks_holding(source->id),
                                   source->id,
                                   &AnimationTrack::id);
    // Remove sources and exact destination collisions in one pass. The ordered
    // winners retain the existing track/frame result order and collision policy.
    std::erase_if(track->keys, [&](const auto& key) {
      return (!duplicate && selected.contains(key.id)) || winners.contains(key.frame);
    });
    for (const auto& [destination, key] : winners) {
      auto inserted = *key;
      inserted.frame = destination;
      if (duplicate) inserted.id = make_uuid_v7();
      results.push_back({track->id, inserted.id});
      track->keys.push_back(std::move(inserted));
    }
    std::ranges::sort(track->keys, {}, &AnimationKey::frame);
    for (std::size_t index = 1; index < track->keys.size(); ++index) {
      if (track->keys[index].frame - track->keys[index - 1].frame < kAnimationKeyFrameGap)
        return false;
    }
    if (validate_curve_time && !valid_animation_curve_time(*track)) return false;
    owners.push_back(track->owner);
    tracker_only = tracker_only && tracking_channel_of_address(track->property);
    if (!rendering_color_of(track->property).empty() &&
        std::ranges::find(colors, std::pair{track->owner, track->property}) == colors.end())
      colors.emplace_back(track->owner, track->property);
  }
  // Moving a key of a 3D color moves where its channels are assembled.
  for (const auto& [owner, property] : colors)
    if (!rendering_colors_fit(candidate, owner, property)) return false;
  std::ranges::sort(owners, {}, &Uuid::text);
  owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
  *this = std::move(candidate);
  mark_animation_changed(std::move(owners), tracker_only);
  if (output) *output = std::move(results);
  return true;
}

bool Document::set_animation_key_interpolation(
    const std::vector<TrackKeyRef>& refs,
    AnimationInterpolation interpolation) noexcept {
  if (refs.empty() || !valid_interpolation(interpolation)) return false;
  Document candidate = *this;
  std::vector<Uuid> owners;
  std::vector<std::pair<Uuid, std::string>> colors;  // Touched 3D color tracks.
  bool tracker_only = true;
  for (const auto& ref : refs) {
    auto track = std::ranges::find(candidate.mutable_animation_tracks_holding(ref.track), ref.track, &AnimationTrack::id);
    if (track == candidate.mutable_animation_tracks_holding(ref.track).end()) return false;
    auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    if (key == track->keys.end()) return false;
    key->interpolation = animation_property_requires_step(track->property) || (discrete(track->value_type) &&
            !animation_property_tweens_integers(track->property))
        ? AnimationInterpolation::step : interpolation;
    owners.push_back(track->owner);
    tracker_only = tracker_only && tracking_channel_of_address(track->property);
    if (!rendering_color_of(track->property).empty() &&
        std::ranges::find(colors, std::pair{track->owner, track->property}) == colors.end())
      colors.emplace_back(track->owner, track->property);
  }
  // A new curve shape can move an assembled 3D color out of gamut at another
  // component's key time; the same check as key edits keeps the file reopenable.
  for (const auto& [owner, property] : colors)
    if (!rendering_colors_fit(candidate, owner, property)) return false;
  std::ranges::sort(owners, {}, &Uuid::text);
  owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
  *this = std::move(candidate);
  mark_animation_changed(std::move(owners), tracker_only);
  return true;
}

namespace {
// Owners in first-seen order. A scan while the list is small, then a hash set kept
// in step with it, so many distinct owners do not cost samples x owners per frame.
// Samples of one owner usually arrive together, so the last owner is checked first.
struct FirstSeenOwners {
  std::vector<Uuid> owners;
  std::unordered_set<Uuid> members;
  void add(const Uuid& owner) {
    if (!owners.empty() && owners.back() == owner) return;
    if (owners.size() < 64) {
      if (std::ranges::find(owners, owner) != owners.end()) return;
    } else {
      if (members.empty()) members.insert(owners.begin(), owners.end());
      if (!members.insert(owner).second) return;
    }
    owners.push_back(owner);
  }
  [[nodiscard]] auto begin() const noexcept { return owners.begin(); }
  [[nodiscard]] auto end() const noexcept { return owners.end(); }
};
}  // namespace

void apply_animation_samples(
    Document& snapshot, const std::vector<AnimationSample>& samples,
    std::uint64_t revision, const std::vector<Uuid>& changed_owners) {
  FirstSeenOwners ramps, effects, noises, profiles, deformer_profiles, graphs;
  // A channel only layers animate has no Base track to resample, so resampling this snapshot
  // must find the authored input rather than the value written below.
  for (const auto& value : samples) {
    if (!value.layered_authored_input || snapshot.animation_layer_authored_value(value.owner, value.property)) continue;
    const auto authored = animation_base_value(snapshot, value.owner, value.property);
    if (const auto* number = authored ? std::get_if<double>(&*authored) : nullptr)
      snapshot.animation_layer_authored_values_.push_back({value.owner, value.property, *number});
  }
  // Compiled samples apply by pass in track order. Unbound samples (swatch and
  // gradient links) bind as they apply and keep the prefix checks below.
  const auto legacy = [](const AnimationSample& value) { return !value.binding; };
  // Grid modes/linking and force kinds govern other channels independently of track order.
  // Layout variant channels sample before the base channels, which override them.
  for (const auto pass : {SamplePass::modes, SamplePass::layout_variants})
    for (const auto& value : samples)
      if (value.binding && value.binding.property->pass == pass)
        (void)apply_bound_sample(snapshot, value.binding, value);
  for (const auto& value : samples) {
    if (value.binding) {
      const auto& property = *value.binding.property;
      if (property.pass != SamplePass::ordinary || !apply_bound_sample(snapshot, value.binding, value)) continue;
      if (property.finalize == SampleFinalize::graph) {
        graphs.add(value.owner);
      } else if (property.finalize == SampleFinalize::appearance) {
        ramps.add(value.owner);
      } else if (property.finalize == SampleFinalize::effects || property.finalize == SampleFinalize::effect_field_layer) {
        effects.add(value.owner);
      } else if (property.finalize == SampleFinalize::noise) {
        noises.add(value.owner);
      } else if (property.finalize == SampleFinalize::deformer_profile) {
        deformer_profiles.add(value.owner);
      } else if (property.finalize == SampleFinalize::node_profile) {
        profiles.add(value.owner);
      }
      continue;
    }
    if (value.property == kAnimationClipDrawingExposures) {
      apply_animation_clip_sheet_sample(snapshot, value);
      continue;
    }
    if(value.property.starts_with(kSoundBeatPrefix))continue;
    if (!apply_gradient_swatch_link_sample(snapshot, value) && !apply_sample(snapshot, value)) continue;
    if (value.property.starts_with(kNodeGraphPrefix)) graphs.add(value.owner);
    if(value.property.starts_with(kDeformerNoiseProfilePrefix)) deformer_profiles.add(value.owner);
    if(value.property.starts_with("profile.")) profiles.add(value.owner);
    if (value.property.starts_with(kSwatchStopPrefix)) {
      ramps.add(value.owner);
    } else if (value.property.starts_with("appearance.")) {
      ramps.add(value.owner);
    } else if (value.property.starts_with("effect.")) {
      effects.add(value.owner);
    }
  }
  apply_color_component_samples(snapshot, samples);
  apply_tracking_track_samples(snapshot, samples);
  // Rich-range overrides resolve against the sampled object font and typography.
  for (const auto& value : samples)
    if (value.binding && value.binding.property->pass == SamplePass::text_ranges)
      (void)apply_bound_sample(snapshot, value.binding, value);
  for(const auto& owner:noises) {
    auto* force=snapshot.mutable_find<PhysicsForceIntent>(owner);
    auto* noise=force?&force->noise:mutable_node_noise_animation_target(snapshot,owner);
    if(noise)normalize_sampled_noise(*noise);
  }
  const auto bound_graph = [](NodeGraphTag& graph) {
    for (auto& node : graph.nodes) {
      if (node.kind == PropertyGraphNodeKind::noise) normalize_sampled_noise(node.noise);
      bound_graph_profiles(node);
    }
  };
  for (const auto& owner : graphs) {
    for (auto& graph : mutable_graph_scopes(snapshot, owner)) bound_graph(graph);
    // FX Graph value nodes animate on their Style definition.
    if (auto* definition = snapshot.mutable_find<StyleDefinitionIntent>(owner))
      for (auto& effect : definition->effects)
        if (effect.type == EffectType::fx_graph) bound_graph(effect.graph.write());
  }
  for(const auto& owner:profiles) bound_node_profiles(snapshot,owner);
  for (const auto& sample : samples) {
    const auto finalize = sample.binding ? sample.binding.property->finalize : SampleFinalize::none;
    if (finalize != SampleFinalize::field_layer && finalize != SampleFinalize::effect_field_layer) continue;
    if (auto* layer = bound_field_layer_in(snapshot, sample.owner, sample.binding, finalize == SampleFinalize::effect_field_layer))
      if (!layer->remap.empty())
        bound_sampled_profile(layer->remap, 0.0, 1.0, false, -1.0);
  }
  for(const auto& owner:deformer_profiles) bound_deformer_noise_profile(snapshot,owner);
  normalize_procedural_ranges(snapshot, samples);
  for (const auto& owner : ramps) sort_animated_ramps(snapshot,owner);
  for (const auto& owner : effects) bound_animated_levels(snapshot,owner);
  // Beat times apply after every other sample; each owner's markers are then bounded once.
  std::vector<Uuid> beats;
  for (const auto& value : samples) {
    const bool beat = value.binding ? value.binding.property->pass == SamplePass::sound_beats
                                    : value.property.starts_with(kSoundBeatPrefix);
    if (beat && apply_sample(snapshot, value) && std::ranges::find(beats, value.owner) == beats.end())
      beats.push_back(value.owner);
  }
  for (const auto& owner : beats) {
    if (auto* field = snapshot.mutable_find<FieldIntent>(owner)) bound_sampled_sound_beats(field->sound_beats);
    else if (auto* effector = snapshot.mutable_find<EffectorIntent>(owner)) bound_sampled_sound_beats(effector->sound_beats);
  }
  snapshot.swatch_links_resolved_ |= std::ranges::any_of(samples, [&](const AnimationSample& value) {
    return legacy(value) && swatch_link_sample(value);
  });
  snapshot.mutation_revision_ = revision;
  // Sampled revisions do not follow the source's history; the evaluator records its own.
  snapshot.change_log_.clear();
  snapshot.last_changed_nodes_ = changed_owners;
  snapshot.last_change_affects_geometry_ = true;
}

void publish_component_edit(Document& document, Document candidate,const std::vector<Uuid>& owners,bool rendered) {
  if (candidate==document) return;
  if (candidate.id()==document.id() && candidate.structural_revision_==document.structural_revision_) {
    // A candidate rebuilt from an older base (a drag preview restarting from press-time intent)
    // can repeat the published render revision, so it always publishes a new one.
    const bool older_base=candidate.mutation_revision_<=document.mutation_revision_;
    candidate.mutation_revision_=document.mutation_revision_+1;
    // An edit that changed rendered state publishes a render revision of its own (one equal to an
    // earlier revision would keep stale cached frames); an overlay-only edit keeps the old one.
    // So does a command on objects nothing reads (unrendered_objects.hpp), when the published
    // frames are its base's.
    const bool unread=rendered && candidate.render_revision_==document.render_revision_ && !owners.empty() &&
        std::ranges::all_of(owners,[&](const Uuid& owner) {
          // The structure is the published one: the command changed values only.
          return unrendered_object(candidate,owner,UnrenderedEdit::values)!=UnrenderedObject::none;
        });
    if (!rendered || unread) candidate.render_revision_=document.render_revision_;
    else if (older_base || candidate.render_revision_!=document.render_revision_)
      candidate.render_revision_=candidate.mutation_revision_;
    FirstSeenOwners changed;
    for (const auto& owner : owners) for (const auto& affected : animation_affected_owners(candidate,owner))
      changed.add(affected);
    candidate.last_changed_nodes_ = std::move(changed.owners);
    candidate.change_log_.retarget(document.mutation_revision_, candidate.mutation_revision_);
  }
  document=std::move(candidate);
}

std::vector<Uuid> animation_affected_owners(const Document& doc, const Uuid& owner) {
  if (doc.find_node_group(owner)) return graph_group_owners(doc, owner);
  if (const auto* layer = doc.find_animation_layer(owner)) return animation_layer_channel_owners(*layer);
  if (const auto* clip = doc.find_animation_clip(owner)) return animation_clip_targets(*clip);
  if (doc.swatches.find_swatch(owner)) return swatch_using_objects(doc, owner);
  if (doc.surface_materials.find(owner)) return doc.surface_materials.users(owner);
  return doc.appearance.find_style_definition(owner) ? doc.appearance.style_owners(owner) : std::vector<Uuid>{owner};
}

bool animation_component_editable(const Document& doc, const AnimationPropertyAddress& address) {
  if (!animatable_property_type(doc,address.owner,address.property)) return false;
  if (swatch_linked_field(doc, address)) return false;  // Animate the swatch or Make Unique.
  if (tracking_channel_locked(doc, address)) return false;  // A locked track's attach offset or Enabled.
  if (doc.surface_materials.find(address.owner)) return true;
  if (doc.find_animation_layer(address.owner)) return true;  // Its settings carry no locks.
  if (doc.find_animation_clip(address.owner)) return true;
  if (doc.swatches.find_swatch(address.owner)) return true;  // Document resources carry no locks.
  if (doc.find_node_group(address.owner))
    return std::ranges::none_of(graph_group_owners(doc, address.owner), [&](const auto& owner) {
      return doc.effective_lock(owner, LockScope::full_branch) || doc.effective_lock(owner, LockScope::transform) ||
          doc.effective_lock(owner, LockScope::hierarchy);
    });
  if (const auto* board=doc.find_artboard(address.owner))
    return !board->locks.contains(LockScope::full_branch) && !board->locks.contains(LockScope::transform);
  if ((address.property.starts_with(kTransformPrefix) || address.property.starts_with(kNodeGraphPrefix) ||
       address.property.starts_with(kPathPointAnimationPrefix) ||
       address.property.starts_with(kGridWarpAnimationPrefix) ||
       is_layout_property(address.property)) &&
       // An FX Graph's value nodes animate on its Style definition, which has no lock of its own.
       !doc.appearance.find_style_definition(address.owner) &&
       doc.effective_lock(address.owner, LockScope::transform)) return false;
  const auto owners=animation_affected_owners(doc,address.owner);
  return !owners.empty() && std::ranges::none_of(owners,[&](const Uuid& owner) {
    return doc.effective_lock(owner,LockScope::full_branch) || doc.effective_lock(owner,LockScope::hierarchy);
  });
}

FrameDocument sampled_document_at_frame(const Document& document, double frame,
                                        std::uint64_t revision,
                                        const std::vector<Uuid>& changed_owners,bool evolve_noise,
                                        const EvalContext* outer) {
  const CmykConversionScope cmyk_scope(document);
  Document sampled = document;
  apply_animation_samples(sampled, sample_animation_frame(document, frame,evolve_noise),
                          revision, changed_owners);
  apply_game_character_skins(sampled);  // GAME-032: the active Skin's drawings, this frame only
  const auto graphs = evaluate_node_graphs(sampled, frame, &document, nullptr, {}, {}, {}, {}, {}, -1, {}, outer);
  apply_graph_writes(sampled, graphs.writes, revision, changed_owners);
  apply_fx_graph_overrides(sampled, graphs.fx_overrides);
  apply_path_point_bindings(sampled);
  sample_alembic_references(sampled, frame);
  return FrameDocument{std::move(sampled)};
}

}  // namespace vecto::core
