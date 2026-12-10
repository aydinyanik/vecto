#include "vecto/core/video_provenance.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
void append(VideoProvenance& result, const VideoProvenance& source) {
  result.complete &= source.complete; result.exact &= source.exact;
  for (const auto& frame : source.contributors)
    if (std::ranges::find(result.contributors, frame) == result.contributors.end()) result.contributors.push_back(frame);
}
bool temporal(const EvaluatedEffect& effect) {
  if (!effect.enabled) return false;
  switch (effect.type) {
    case EffectType::video_denoise: return effect.video_denoise.strength > 0;
    case EffectType::auto_gain: return effect.auto_gain.use_reference_frame;
    case EffectType::edge_smoothing: return effect.edge_smoothing.temporal_stability > 0;
    case EffectType::color_simplify: return effect.color_simplify.temporal_stability > 0;
    case EffectType::ink_lines: return effect.ink_lines.temporal_stability > 0;
    case EffectType::deflicker: return effect.deflicker.strength > 0;
    case EffectType::nan_cleanup: return effect.nan_cleanup.method == NanCleanupMethod::frames;
    case EffectType::echo: case EffectType::motion_blur: case EffectType::temporal_shift:
    case EffectType::datamosh: case EffectType::organic_flow: case EffectType::ink_bleed:
    case EffectType::reaction_diffusion: case EffectType::lenia: return true;
    default: return false;
  }
}
bool scene_temporal(const EvaluatedScene& scene, unsigned depth) {
  if (depth > 32) return true;
  for (const auto& item : scene.items) {
    for (const auto& style : item.style_program) for (const auto& effect : style.effects)
      if (temporal(effect)) return true;
    if (item.filter_input && scene_temporal(*item.filter_input, depth + 1)) return true;
  }
  for (const auto& scope : scene.paint_scopes) for (const auto& style : scope.filters)
    for (const auto& effect : style.effects) if (temporal(effect)) return true;
  return false;
}
VideoProvenance collect(const DrawItem& item, unsigned depth, const Document* document, bool wait, std::stop_token stop) {
  VideoProvenance result;
  if (stop.stop_requested()) { result.exact = false; return result; }
  if (depth > 32) { result.complete = false; return result; }
  if (!document && item.video_provenance && item.video_provenance->aggregated) return *item.video_provenance;
  const auto* image = document ? document->raster.find_image(item.source.empty() ? item.owner : item.source) : nullptr;
  if (image && image->video && image->video_source) {
    // Re-query disposable analysis on pending retries even when current pixels
    // are unchanged. Final evaluation settles before selecting neighbours.
    const auto cadence = image->video_source->cadence(wait, stop);
    RetimedFrame frame;frame.pixels=item.image_pixels;frame.retime=item.video_retime;frame.exact=!item.image_pending;
    append(result,*video_provenance(frame,item.image_key,cadence.get()));
  } else if (item.video_provenance && !item.video_provenance->aggregated) append(result, *item.video_provenance);
  else if (item.video_retime || item.image_pending) result.complete = false;
  result.exact &= !item.image_pending && !stop.stop_requested();
  if (item.filter_input) for (const auto& child : item.filter_input->items) append(result, collect(child, depth + 1, document, wait, stop));
  // References can supply additional video pixels. Until their provenance is
  // explicitly aggregated, conservatively decline temporal fusion.
  for (const auto& style : item.style_program) for (const auto& effect : style.effects)
    if (effect.enabled && (effect.mask_scene || effect.lens_scene || effect.fx_reference_scene || effect.texture_scene || effect.st_map_scene || effect.focus_blur_depth_scene || effect.surface_scene || effect.surface_reflection_scene ||
         effect.light_wrap_scene || effect.tone_matte_scene || effect.transition_scene || effect.keyer_plate_scene || effect.keyer_solid_scene ||
        effect.keyer_garbage_scene || effect.refine_matte_keep_scene || effect.refine_matte_remove_scene || effect.lens_flare_dirt_scene)) result.complete = false;
  return result;
}
}
std::shared_ptr<const VideoProvenance> video_provenance(const RetimedFrame& frame, const std::string& source, const VideoCadence* cadence) {
  auto result = std::make_shared<VideoProvenance>();
  result->exact = frame.exact; result->complete = !source.empty() && bool(frame.pixels);
  if (cadence && !cadence->ready) result->exact = false;
  const auto add = [&](const std::shared_ptr<const ImagePixels>& pixels) {
    if (!pixels) { result->complete = false; return; }
    const double start = pixels->frame_begin;
    double end = pixels->frame_end;
    // A decoder's final frame has no following timestamp. Its stable source ID
    // still carries the known clip endpoint; do not discard that observation.
    if (end <= start && pixels->source_frame &&
        std::abs(pixels->source_frame->seconds() - start) < 1e-9) end = pixels->source_frame->end_seconds();
    if (!std::isfinite(start) || !std::isfinite(end) || end <= start) { result->complete = false; return; }
    const VideoFrameContributor contributor{source, start, end};
    if (std::ranges::find(result->contributors, contributor) == result->contributors.end()) result->contributors.push_back(contributor);
    if (cadence && cadence->ready && !cadence->begins.empty()) {
      auto next = std::upper_bound(cadence->begins.begin(), cadence->begins.end(), pixels->frame_begin + 1e-9);
      if (next != cadence->begins.begin()) {
        const double begin = *std::prev(next);
        const VideoFrameContributor known_duplicate{source + "/cadence", begin, next == cadence->begins.end() ? end : *next};
        if (std::ranges::find(result->contributors, known_duplicate) == result->contributors.end()) result->contributors.push_back(known_duplicate);
      }
    }
  };
  add(frame.pixels);
  if (frame.retime) add(frame.retime->next);
  return result;
}
VideoProvenance video_input_provenance(const DrawItem& item, const Document* document, bool wait, std::stop_token stop) { return collect(item, 0, document, wait, stop); }
bool independent_video_inputs(const VideoProvenance& a, const VideoProvenance& b) noexcept {
  if (!a.complete || !b.complete || !a.exact || !b.exact || a.contributors.empty() || b.contributors.empty()) return false;
  for (const auto& left : a.contributors) for (const auto& right : b.contributors)
    if (left.source == right.source && left.begin < right.end && right.begin < left.end) return false;
  // Replaced/missing constituents are not observations of the same input.
  const auto same_sources = [](const auto& left, const auto& right) {
    return std::ranges::all_of(left, [&](const auto& frame) {
      return std::ranges::any_of(right, [&](const auto& other) { return frame.source == other.source; });
    });
  };
  return same_sources(a.contributors, b.contributors) && same_sources(b.contributors, a.contributors);
}
bool upstream_temporal_input(const DrawItem& item, const EvaluatedEffect& target) {
  if (item.filter_input && scene_temporal(*item.filter_input, 0)) return true;
  for (const auto& style : item.style_program) for (const auto& effect : style.effects) {
    if (effect.effect == target.effect && effect.tag == target.tag) return false;
    if (target.fx_graph_input && target.group == effect.effect)
      // An FX Graph member: only the nodes feeding it count (fx-graph.md, section 16).
      return std::ranges::any_of(target.fx_graph_input->steps, [&](const FxGraphStep& step) {
        const auto* member = fx_graph_step_effect(style.effects, step);
        return member && temporal(*member);
      });
    if (temporal(effect)) return true;
  }
  return false;
}
} // namespace vecto::core
