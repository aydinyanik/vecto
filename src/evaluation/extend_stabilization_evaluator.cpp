#include "extend_stabilization_state.hpp"
#include "vecto/geometry/generate.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

bool curvature_mode(const GenerateModifierIntent& value) {
  return value.kind == GenerateModifierKind::extend_curve &&
      value.extend_mode != ExtendCurveMode::linear && value.extend_mode != ExtendCurveMode::reflective;
}

bool same_occurrence(const DrawItem& a, const DrawItem& b) {
  return a.owner == b.owner && a.source == b.source && a.generated_instance == b.generated_instance &&
      a.instance_index == b.instance_index && a.instance_source_index == b.instance_source_index &&
      a.continuous_blend_owner == b.continuous_blend_owner;
}

struct OccurrenceHash {
  std::size_t operator()(const DrawItem* item) const {
    std::size_t value{};
    const auto combine = [&](std::size_t part) { value ^= part + 0x9e3779b9 + (value << 6) + (value >> 2); };
    combine(std::hash<std::string>{}(item->owner.text()));
    combine(std::hash<std::string>{}(item->source.text()));
    combine(item->generated_instance);
    combine(item->instance_index);
    combine(item->instance_source_index);
    if (item->continuous_blend_owner) combine(std::hash<std::string>{}(item->continuous_blend_owner->text()));
    return value;
  }
};

struct OccurrenceEqual {
  bool operator()(const DrawItem* a, const DrawItem* b) const { return same_occurrence(*a, *b); }
};

}  // namespace

void RectangleEvaluator::begin_extend_frame(const Document& document, double frame, std::vector<Uuid>& changed) {
  if (!extend_stabilization_) extend_stabilization_ = std::make_shared<ExtendStabilizationState>();
  auto& state = *extend_stabilization_;
  if (state.revision != document.mutation_revision() || state.document != document.id()) state.history.reset();
  const bool animated = std::ranges::any_of(document.composed_read_animation_tracks(),
      [](const auto& track) { return track.enabled && !track.keys.empty(); });
  if (animated && (state.frame != frame || state.revision != document.mutation_revision() ||
                   state.document != document.id())) {
    for (const auto& generate : document.generate_modifiers()) {
      if (generate.kind != GenerateModifierKind::extend_curve) continue;
      // Read these switches at the requested time, not at their authored defaults.
      const auto at = [&](std::string_view property) {
        const auto* track = document.find_raw_only_animation_track(generate.id, property);
        return track && track->enabled ? sample_track(*track, frame) : std::optional<AnimationValue>{};
      };
      const auto stabilized = at(kExtendStabilize), back = at(kExtendFramesBack), forward = at(kExtendFramesForward);
      const bool enabled = stabilized ? std::get<bool>(*stabilized) : generate.extend_stabilize;
      const auto before = back ? std::get<std::int64_t>(*back) : generate.extend_frames_back;
      const auto after = forward ? std::get<std::int64_t>(*forward) : generate.extend_frames_forward;
      if (enabled && (before || after) && std::ranges::find(changed, generate.id) == changed.end())
        changed.push_back(generate.id);
    }
  }
  state.authored = animated ? &document : nullptr;
  state.frame = frame;
  state.revision = document.mutation_revision();
  state.document = document.id();
}

bool RectangleEvaluator::capture_extend_input(const GenerateModifierIntent& generate, const Uuid& owner,
    AffineTransform matrix, const std::vector<DrawItem>& items) {
  if (!extend_stabilization_ || extend_stabilization_->capture_modifier != generate.id ||
      extend_stabilization_->capture_owner != owner) return false;
  extend_stabilization_->captured = items;
  extend_stabilization_->capture_matrix = matrix;
  return true;
}

std::vector<geometry::ExtendCurveSample> RectangleEvaluator::sample_extend_inputs(
    const GenerateModifierIntent& generate, const Uuid& owner, std::span<const DrawItem* const> inputs,
    std::optional<EvaluationWarning>& warning) {
  std::vector<geometry::ExtendCurveSample> result;
  if (!curvature_mode(generate) || !generate.extend_stabilize || generate.extend_distance <= 0 ||
      (!generate.extend_start && !generate.extend_end) ||
      (!generate.extend_frames_back && !generate.extend_frames_forward) || inputs.empty() ||
      !extend_stabilization_ || !extend_stabilization_->authored) return result;
  auto& state = *extend_stabilization_;
  const auto& authored = *state.authored;
  const auto* artboard = authored.owning_artboard(generate.id);
  if (!artboard) return result;
  const auto warn = [&](const char* detail) {
    if (!warning) warning = EvaluationWarning{generate.id, detail, false};
    else warning->deterministic = false;
  };
  if (!state.history) state.history = std::make_shared<RectangleEvaluator>();
  auto& history = *state.history;
  history.image_pixels_ = image_pixels_;
  history.image_trace_cache_ = image_trace_cache_;
  history.sound_audio_ = sound_audio_; history.data_tables_ = data_tables_;
  history.output_fonts_ = output_fonts_;
  history.available_font_families_ = available_font_families_;
  history.font_environment_generation_ = font_environment_generation_;
  history.set_quality(quality_);
  (void)history.set_view_scale(view_scale_);
  if (!history.extend_stabilization_) history.extend_stabilization_ = std::make_shared<ExtendStabilizationState>();
  auto& capture = *history.extend_stabilization_;
  const auto previous_capture = capture.capture_modifier;
  capture.capture_modifier = generate.id;
  capture.capture_owner = owner;
  // Sampling the authored graph at absolute times makes random-access export
  // identical to playback. A history evaluator has no temporal source: nested
  // Extend stages use their spatial estimates, just as Echo bounds its history.
  std::vector<Uuid> changed{generate.id};
  if (previous_capture && previous_capture != generate.id) changed.push_back(*previous_capture);
  for (const auto& track : authored.composed_read_animation_tracks()) {
    if (!track.enabled) continue;
    for (const auto& affected : animation_affected_owners(authored, track.owner))
      if (std::ranges::find(changed, affected) == changed.end()) changed.push_back(affected);
  }
  // Each stage has the same bounded budget on warm and cold evaluation. A
  // shared, consumed frame budget would make output depend on which other
  // subtrees happened to be cached. Frame counts bound this to 60 snapshots.
  std::size_t remaining_segments = 1'000'000;
  std::unordered_map<const DrawItem*, std::size_t, OccurrenceHash, OccurrenceEqual> counts;
  std::vector<std::size_t> ordinals;
  ordinals.reserve(inputs.size());
  for (const auto* item : inputs) ordinals.push_back(counts[item]++);
  const auto sample = [&](int offset, std::uint32_t radius) {
    if (!remaining_segments) {
      warn("Extend stabilization sample budget reached; remaining samples use spatial bending");
      return false;
    }
    const auto& timeline = authored.timeline(artboard->id);
    const double time = std::clamp(*state.frame + offset,
        static_cast<double>(timeline.playback_start), static_cast<double>(timeline.playback_end));
    const auto revision = std::max(history.document_revision_ + 1, authored.mutation_revision() + 1);
    auto document = sampled_document_at_frame(authored, time, revision, changed,true);
    capture.captured.clear();
    // Invalidate the intercepted stage even when animation holds its current
    // value. Other subtrees and immutable source geometry remain cacheable.
    const auto evaluated = history.evaluate(document, artboard->id, context_);
    const auto local = inverse(capture.capture_matrix);
    if (evaluated.warning || !local || capture.captured.empty()) {
      warn("Extend upstream animation sample unavailable; spatial bending retained");
      return true;
    }
    std::size_t count{};
    for (const auto& item : capture.captured) if (item.path) count += item.path->elements.size();
    if (count > remaining_segments) {
      remaining_segments = 0;
      warn("Extend stabilization geometry budget reached; remaining samples use spatial bending");
      return false;
    }
    remaining_segments -= count;
    const double weight = 1.0 - static_cast<double>(std::abs(offset)) / (radius + 1.0);
    std::unordered_map<const DrawItem*, std::vector<const DrawItem*>, OccurrenceHash, OccurrenceEqual> occurrences;
    for (const auto& item : capture.captured) if (item.path) occurrences[&item].push_back(&item);
    for (std::size_t index = 0; index < inputs.size(); ++index) {
      // Repeated geometry parts of one logical source retain their occurrence
      // ordinal; unrelated paths are never matched by nearest position.
      const auto occurrence = occurrences.find(inputs[index]);
      if (occurrence == occurrences.end() || ordinals[index] >= occurrence->second.size()) continue;
      const auto* found = occurrence->second[ordinals[index]];
      const auto path = transform_canonical_path(found->path, compose(*local, found->world_matrix));
      if (!path) continue;
      result.push_back({index, geometry::sample_extend_bending(*path, generate.extend_distance, quality_), weight});
    }
    return true;
  };
  for (std::uint32_t frame = 1; frame <= std::max(generate.extend_frames_back, generate.extend_frames_forward); ++frame) {
    if (frame <= generate.extend_frames_back && !sample(-static_cast<int>(frame), generate.extend_frames_back)) break;
    if (frame <= generate.extend_frames_forward && !sample(static_cast<int>(frame), generate.extend_frames_forward)) break;
  }
  capture.captured.clear();
  return result;
}

}  // namespace vecto::core
