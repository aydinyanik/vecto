#include "vecto/core/evaluator.hpp"
#include "vecto/core/evaluated_input.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_compile.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/merge_effect.hpp"
#include "animation_time_dependencies.hpp"
#include "vecto/core/object_motion.hpp"
#include "effect_compare_scope.hpp"
#include "video_denoise_pending.hpp"
#include "scalar_noise_evaluator.hpp"
#include "layer_3d_capture.hpp"
#include "object_motion_resolver.hpp"
#include "motion_blur_deformation.hpp"

#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>
#include <numeric>
#include <unordered_set>

namespace vecto::core {
namespace {
#include "filter_layer_echo.inc"
bool matching_echo_item(const DrawItem& a, const DrawItem& b) {
  return a.owner == b.owner && a.source == b.source &&
      a.artboard_owner == b.artboard_owner && a.generated_instance == b.generated_instance &&
      a.instance_index == b.instance_index && a.instance_source_index == b.instance_source_index &&
      a.member_index == b.member_index && a.member_count == b.member_count && a.member_draw_order == b.member_draw_order &&
      a.instance_source_root == b.instance_source_root && a.clone_occurrences == b.clone_occurrences &&
      a.expansion_path == b.expansion_path &&
      a.role == b.role && a.continuous_blend_parameter == b.continuous_blend_parameter;
}

// The bounds of the image `input_schedule` (fx_graph_input_schedule) produces from `input`.
Rect fx_graph_input_bounds(Rect input, const EvaluatedFxGraph& input_schedule,
                           const std::vector<EvaluatedEffect>& effects) {
  return walk_fx_graph(input_schedule, input, input, Rect{},
      [&](const FxGraphStep& step, const Rect& in) {
        const auto* member = fx_graph_step_effect(effects, step);
        if (!member || !member->enabled) return in;
        EvaluatedEffect scratch;
        const auto out = effect_visual_bounds(in, pass_view(*member, step.path, scratch), {});
        return step.masked() ? united(out, in) : out;
      },
      [&](const FxGraphStep& step, const Rect& back, const Rect& front) {
        const auto* merge = fx_graph_step_effect(effects, step);
        if (!merge || !merge_moves_front(merge->transform)) return united(back, front);
        return united(back, merge_front_bounds(front, *merge, {}));
      },
      [&](const FxGraphStep& step) { return fx_graph_switch_port(effects, step); });
}

// History ends at the input of this effect, not the final object pixels.
// Other temporal stages are bypassed to make history finite and nonrecursive.
bool truncate_echo_input(DrawItem& item, const EvaluatedEffect& echo) {
  bool found{};
  for (std::size_t s = 0; s < item.style_program.size(); ++s) {
    auto& style = item.style_program[s];
    const auto at = std::ranges::find_if(style.effects, [&](const EvaluatedEffect& e) {
      return e.effect == echo.effect && e.tag == echo.tag;
    });
    if (at != style.effects.end()) {
      const auto graph = cut_fx_graph_at_input(style.effects, at, echo);
      // Mask objects follow the style tags. Keep those on a retained FX/group or
      // appearance entry; object masks and masks on removed FX apply downstream.
      auto& programs = item.style_program.edit();
      std::unordered_set<Uuid> retained;
      for (std::size_t k = 0; k <= s; ++k)
        for (const auto& e : programs[k].effects) retained.insert(e.effect);
      const auto downstream = [&](const EvaluatedStyleProgram& program) {
        const auto* binding = program.effects.empty() ? nullptr : &program.effects.front();
        if (!binding || binding->type != EffectType::mask || binding->effect != program.tag ||
            mask_targets(binding->mask.target, MaskTarget::object)) return true;
        // The cut FX Graph's Output is the member's input: masks after its body do not apply.
        if (graph && binding->mask_target == *graph && binding->mask.placement != MaskPlacement::input) return true;
        return mask_targets(binding->mask.target, MaskTarget::effect | MaskTarget::group) &&
            (!binding->mask_target || !retained.contains(*binding->mask_target));
      };
      programs.erase(std::remove_if(programs.begin() + std::ptrdiff_t(s + 1), programs.end(), downstream), programs.end());
      found = true;
      break;
    }
  }
  for (auto& style : item.style_program)
    for (auto& e : style.effects)
      if (e.type == EffectType::edge_smoothing) {
        // Retain upstream spatial smoothing while breaking recursive history.
        e.edge_smoothing.temporal_stability = 0; e.temporal_samples.clear();
      } else if (e.type == EffectType::nan_cleanup) {
        // A captured frame repairs its own defects without reading further frames.
        e.nan_cleanup.method = e.nan_cleanup.method == NanCleanupMethod::frames ? NanCleanupMethod::neighbors
                                                                               : e.nan_cleanup.method;
        e.temporal_samples.clear();
      } else if (e.type == EffectType::ink_lines) {
        e.ink_lines.temporal_stability = 0; e.temporal_samples.clear();
      } else if (e.type == EffectType::color_simplify || (e.type == EffectType::auto_gain && e.auto_gain.use_reference_frame) || e.type == EffectType::echo || e.type == EffectType::motion_blur || e.type == EffectType::temporal_shift || e.type == EffectType::datamosh || e.type == EffectType::organic_flow || e.type == EffectType::ink_bleed || is_grid_simulation(e.type) || e.type == EffectType::video_denoise || e.type == EffectType::deflicker) {
        e.enabled = false; e.echo_samples.clear(); e.motion_blur_layers = {}; e.temporal_samples.clear(); e.temporal_ready = false;
        e.motion_blur_snapshots.clear();
        e.datamosh_source.reset();
      }
  const auto excluded = [&](const auto& entry) {
    return (echo.echo_content == EchoContent::fill_only && entry.kind == AppearanceEntryKind::stroke) ||
           (echo.echo_content == EchoContent::stroke_only && entry.kind == AppearanceEntryKind::fill);
  };
  std::erase_if(item.appearance_program.edit(), excluded);
  std::erase_if(item.appearance_layers.edit(), excluded);
  for (auto& style : item.style_program) std::erase_if(style.entries.edit(), excluded);
  if (echo.echo_content == EchoContent::stroke_only) item.image_pixels.reset();
  item.composite_scopes.clear(); // Current owner isolation applies once, outside FX.
  if (!item.filter_input) update_appearance_visual_bounds(item);
  return found;
}

struct EchoRequest {
  DrawItem* owner;
  EvaluatedEffect* effect;
  double frame, age;
  std::optional<std::size_t> filter_scope;
};

#include "motion_blur_evaluator.inc"
#include "temporal_shift_evaluator.inc"

void append_echo_sample(const EchoRequest& request, const DrawItem& historical) {
  auto& effect = *request.effect;
  auto copy = std::make_shared<DrawItem>(historical);
  if (!truncate_echo_input(*copy, effect)) return;
  const double opacity = std::clamp(evaluate_spline_profile(effect.echo_profiles[0], request.age).value_or(1-request.age), 0.0, 1.0);
  const double hue = std::clamp(evaluate_spline_profile(effect.echo_profiles[1], request.age).value_or(0), -180.0, 180.0);
  const double scale = std::clamp(evaluate_spline_profile(effect.echo_profiles[2], request.age).value_or(1), 0.0, 2.0);
  if (opacity == 0 || scale == 0) return;
  const auto b = copy->path ? copy->path->bounds : copy->local_bounds;
  const Point center{b.x + b.width/2, b.y + b.height/2};
  const AffineTransform scaling{scale, 0, 0, scale, center.x*(1-scale), center.y*(1-scale)};
  const auto relative = compose(*inverse(request.owner->world_matrix),
                                compose(copy->world_matrix, scaling));
  const Rect local = captured_picture_bounds(*copy);
  effect.echo_samples.push_back({std::move(copy), relative,
      transformed_bounds(local, relative), opacity, hue});
}

// Temporal FX that read their samples only by offset from the current frame. Their
// `temporal_identity` keys effect rasters in place of the samples (renderer
// effect_style_key), so it is kept across evaluations while the samples are the same.
bool relative_temporal_effect(EffectType type) noexcept {
  return type == EffectType::color_simplify || type == EffectType::edge_smoothing ||
      type == EffectType::ink_lines || type == EffectType::deflicker || type == EffectType::nan_cleanup;
}

bool same_temporal_sample(const EvaluatedTemporalSample& a, double a_frame,
                          const EvaluatedTemporalSample& b, double b_frame) {
  const auto& x = a.source;
  const auto& y = b.source;
  if (a.frame - a_frame != b.frame - b_frame || x.to_owner != y.to_owner ||
      x.owner_bounds != y.owner_bounds || x.opacity != y.opacity || x.hue != y.hue) return false;
  if (x.item == y.item) return true;
  return x.item && y.item && same_evaluated_input(*x.item, *y.item);
}

// The samples each temporal FX saw at its last evaluation, in any evaluator: the playback
// fill and the canvas evaluate frames in their own evaluators. Bounded, newest first.
struct TemporalIdentityMemo final {
  struct Entry final {
    std::string key;
    double frame{};
    std::vector<EvaluatedTemporalSample> samples;
    std::shared_ptr<const std::uint8_t> identity;
  };
  std::mutex mutex;
  std::list<Entry> entries;
};

TemporalIdentityMemo& temporal_identity_memo() {
  static TemporalIdentityMemo memo;
  return memo;
}

// Equal samples at equal offsets give the same picture at any frame: reuse the identity the
// effect had when it last saw them, so its rasters (and those of FX after it) are reused.
void keep_temporal_identity(const Document& document, const DrawItem& item, EvaluatedEffect& effect,
                            double frame) {
  if (!relative_temporal_effect(effect.type) || !effect.temporal_identity) return;
  const auto key = document.id().text() + ":" + item.owner.text() + ":" + item.source.text() + ":" +
      std::to_string(item.instance_index) + ":" + effect.effect.text() + ":" + effect.tag.text();
  auto& memo = temporal_identity_memo();
  const std::lock_guard lock(memo.mutex);
  const auto found = std::ranges::find(memo.entries, key, &TemporalIdentityMemo::Entry::key);
  if (found != memo.entries.end()) {
    const bool same = found->samples.size() == effect.temporal_samples.size() &&
        std::ranges::equal(found->samples, effect.temporal_samples, [&](const auto& old, const auto& now) {
          return same_temporal_sample(old, found->frame, now, frame);
        });
    if (same) effect.temporal_identity = found->identity;
    memo.entries.erase(found);
  }
  memo.entries.push_front({key, frame, effect.temporal_samples, effect.temporal_identity});
  constexpr std::size_t kMemoEntries = 64;
  if (memo.entries.size() > kMemoEntries) memo.entries.pop_back();
}

} // namespace

#include "datamosh_evaluator.inc"

void RectangleEvaluator::bind_echo_history(const Document& document, double frame,
    std::optional<Uuid> artboard, EvaluationResult& result) {
  // Video Denoise neighbours or Temporal Shift samples still on provisional decoder frames
  // are captured again once exact frames can arrive.
  const bool retry_pending = pending_temporal_sources(scene_);
  // Empty damage is an unchanged picture, like none at all.
  const bool damaged = result.dirty_region && !result.dirty_region->empty();
  // Fewer deformation snapshots were taken while interacting: take the rest once that ends.
  const bool coarse_snapshots = deformation_evaluator_ && deformation_quality_ != quality_;
  if (echo_frame_ == frame && temporal_source_revision_ == document.mutation_revision() && !damaged &&
      !retry_pending && !coarse_snapshots) return;
  // Over a document that is the same on every frame (no keys, cels or clocks), the
  // history bound at an earlier frame is the history of this one too.
  if (echo_frame_ && temporal_source_revision_ == document.mutation_revision() && !damaged &&
      !retry_pending && !coarse_snapshots && !playback_input_moves(document)) return;
  echo_frame_ = frame;
  temporal_source_revision_ = document.mutation_revision();
  if (datamosh_state_) ++datamosh_state_->pass;
  const auto add_bounds = [](std::optional<Rect>& target, Rect bounds) {
    target = target ? united(*target, bounds) : bounds;
  };
  const auto has_temporal_effect = [](const auto& styles) {
    return std::ranges::any_of(styles, [](const auto& style) {
      return std::ranges::any_of(style.effects, [](const auto& effect) { return temporal_effect(effect.type, effect.auto_gain.use_reference_frame); });
    });
  };
  // Animated properties and node graphs also sample frames without temporal FX.
  // Their published bounds already include camera projection and defocus; a
  // no-op history pass must not replace them with source-plane appearance bounds.
  if (std::ranges::none_of(scene_.items.view(), [&](const auto& item) {
        return has_temporal_effect(item.style_program);
      }) && std::ranges::none_of(scene_.paint_scopes, [&](const auto& scope) {
        return has_temporal_effect(scope.filters);
      })) {
    // Removing the last temporal effect must still invalidate its old trail.
    if (echo_previous_bounds_) {
      add_bounds(result.dirty_region, *echo_previous_bounds_);
      scene_.paint_identity = std::make_shared<const std::uint8_t>(0);
      scene_.dirty_region = result.dirty_region;
      ++scene_.generation;
    }
    echo_previous_bounds_.reset();
    echo_evaluator_.reset();
    deformation_evaluator_.reset();
    datamosh_state_.reset();
    frozen_temporal_.clear();
    return;
  }
  std::optional<Rect> trail_bounds;
  std::size_t scan_budget = 8192;
  bool limited{};
  std::vector<EchoRequest> requests;
  std::vector<EchoRequest> core_requests;
  std::vector<EchoRequest> temporal_plans;
  std::vector<DeformationPlan> deformation_plans;
  struct FrozenPlan final {
    EchoRequest plan;
    std::string key;
    std::vector<double> times;
  };
  std::vector<FrozenPlan> frozen_plans;
  std::unordered_set<std::string> frozen_seen;
  std::vector<std::size_t> echo_items;
  const auto warn = [&](const Uuid& id, std::string message) {
    if (!result.warning) result.warning = EvaluationWarning{id, std::move(message), false};
  };
  std::vector<DrawItem> layer_items;
  std::vector<std::size_t> layer_scopes;
  for (std::size_t i = 0; i < scene_.paint_scopes.size(); ++i) {
    const auto& scope = scene_.paint_scopes[i];
    if (!scope.filter_layer) continue;
    layer_items.push_back(filter_echo_owner(scene_, scope));
    layer_scopes.push_back(i);
  }
  // Samples in Anchored means copies, not copies squared worth of temporal
  // scene evaluations. Share a bounded integration budget across those copies.
  std::size_t progressive_copies{};
  const auto count_copies = [&](const DrawItem& item) {
    if (!item.paint_visible) return;
    for (const auto& style : item.style_program) for (const auto& effect : style.effects) {
      const double shutter = effect.motion_blur_override ? effect.motion_blur_shutter
          : document.timeline(item.artboard_owner).shutter_angle;
      if (effect.enabled && effect.type == EffectType::motion_blur && shutter > 0 &&
          effect.motion_blur_mode == MotionBlurMode::object_motion &&
          effect.motion_blur_rendering == MotionBlurRendering::anchored && effect.motion_blur_alignment != 0)
        progressive_copies += static_cast<std::size_t>(std::max(0, effect.motion_blur_samples - 1));
    }
  };
  for (const auto& item : scene_.items) count_copies(item);
  for (const auto& item : layer_items) count_copies(item);
  const auto anchored_taps = static_cast<std::int32_t>(std::clamp<std::size_t>(
      2048 / std::max<std::size_t>(1, progressive_copies), 2, 16));
  for (std::size_t index = 0; index < scene_.items.size() + layer_items.size(); ++index) {
    const bool is_layer = index >= scene_.items.size();
    auto& item = is_layer ? layer_items[index - scene_.items.size()] : scene_.items[index];
    if (std::ranges::none_of(item.style_program.view(), [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& effect) { return temporal_effect(effect.type, effect.auto_gain.use_reference_frame); });
        })) continue;
    const double start = document.timeline(item.artboard_owner).playback_start;
    bool has_echo{};
    const auto owner_inverse = inverse(item.world_matrix);
    for (auto& style : item.style_program) {
      for (auto& effect : style.effects) {
        if (!temporal_effect(effect.type, effect.auto_gain.use_reference_frame)) continue;
        // Live grid simulations run on the canvas in real time, outside the timeline replay.
        if (grid_simulation_live(effect)) continue;
        effect.echo_samples.clear();
        effect.motion_blur_layers = {};
        effect.motion_blur_snapshots.clear();
        effect.temporal_samples.clear(); effect.temporal_identity.reset(); effect.temporal_ready = false;
        effect.temporal_motion.clear(); effect.temporal_motion_bounds = {};
        effect.temporal_geometry.reset();
        effect.datamosh_source.reset();
        effect.auto_gain_reference_maps.clear();
        if (!effect.enabled || effect.baked_bypass || !item.paint_visible) continue;
        has_echo = true;
        if (!owner_inverse) {
          warn(item.owner, "Echo bypassed: current object transform is singular");
          continue;
        }
        if (effect.type == EffectType::datamosh || effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed ||
            is_grid_simulation(effect.type)) {
          if (!has_effect_opacity(effect)) continue;
          bind_datamosh_history(document, item, effect,
              is_layer ? &scene_.paint_scopes[layer_scopes[index - scene_.items.size()]] : nullptr, frame);
          continue;
        }
        if (effect.type == EffectType::video_denoise) {
          effect.denoise_source.reset();
          effect.denoise_upstream_temporal = false; effect.denoise_limited = false; effect.denoise_pending = false; effect.denoise_boundary = false; effect.denoise_input.reset();
          const bool strength_field = std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
            return map.property == "video_denoise.strength" && map.support_maximum > 0;
          });
          if ((effect.video_denoise.strength <= 0 && !strength_field) || !has_effect_opacity(effect)) continue;
          const auto scope = is_layer ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt;
          auto current = scope ? historical_filter_input(scene_, *scope, effect, false) : item;
          effect.denoise_upstream_temporal = upstream_temporal_input(current, effect);
          if (effect.denoise_upstream_temporal) warn(item.owner,
              "An earlier temporal effect is omitted from neighbouring samples. Move Video Denoise before temporal effects for reliable results.");
          (void)truncate_echo_input(current, effect);
          auto provenance = video_input_provenance(current, &document, quality_ == EvaluationQuality::final || PlaybackCache::on_worker(), video_analysis_stop_);
          // Current input can still contain earlier temporal pixels or a
          // separately evaluated input mask. Never claim complete provenance
          // when those contributors are absent from the neighbour capture.
          if (effect.denoise_upstream_temporal) provenance.complete = false;
          for (const auto& program : item.style_program) for (const auto& mask : program.effects)
            if (mask.enabled && mask.type == EffectType::mask && mask.mask_scene &&
                (!mask.mask_target || mask.mask_target == effect.effect)) provenance.complete = false;
          provenance.aggregated = true;
          effect.denoise_input = std::make_shared<const VideoProvenance>(std::move(provenance));
          current.video_provenance = effect.denoise_input;
          effect.denoise_source = std::make_shared<const DrawItem>(std::move(current));
          effect.denoise_pending = !effect.denoise_input->exact;
          if (effect.denoise_input->contributors.empty()) continue;
          // A scrub may still be decoding its current input. Do not let the
          // two history requests displace that seek in the bounded async queue.
          // Exact arrival already retries this provisional effect at the same time.
          if (effect.denoise_pending) continue;
          effect.temporal_identity = std::make_shared<const std::uint8_t>(0);
          effect.temporal_frame = frame;
          if (requests.size() + 2 > 512) { limited = true; effect.denoise_pending = true; continue; }
          for (const double time : {frame - 1, frame + 1}) {
            if (time < start || time > document.timeline(item.artboard_owner).playback_end) { effect.denoise_boundary = true; continue; }
            requests.push_back({&item, &effect, time, 0, scope});
          }
          continue;
        }
        if (effect.type == EffectType::auto_gain) {
          if (requests.size() >= 512) { limited = true; continue; }
          effect.temporal_identity = std::make_shared<const std::uint8_t>(0);
          requests.push_back({&item, &effect, effect.auto_gain.reference_frame, 0,
              is_layer ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt});
          continue;
        }
        if (effect.type == EffectType::temporal_shift) {
          if (!has_effect_opacity(effect)) continue;
          EchoRequest plan{&item, &effect, frame, 0, is_layer ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt};
          const auto planned = requests.size();
          if (!plan_temporal_shift(document, plan, frame, quality_, view_scale_, requests)) limited = true;
          if (!effect.temporal_ready || !effect.temporal_motion.empty()) continue;
          if (effect.temporal_shift.freeze && requests.size() > planned) {
            // Frozen source times do not follow the playhead: reuse the exact capture.
            FrozenPlan frozen{plan, item.owner.text() + ":" + effect.effect.text() + ":" + effect.tag.text(), {}};
            for (auto at = planned; at < requests.size(); ++at) frozen.times.push_back(requests[at].frame);
            frozen_seen.insert(frozen.key);
            const auto found = frozen_temporal_.find(frozen.key);
            if (found != frozen_temporal_.end() && found->second.document == document.id() &&
                found->second.revision == document.render_revision() && found->second.quality >= quality_ &&
                found->second.view_scale == view_scale_ && found->second.times == frozen.times) {
              requests.erase(requests.begin() + static_cast<std::ptrdiff_t>(planned), requests.end());
              restore_temporal_samples(plan, found->second.samples);
              continue;
            }
            frozen_plans.push_back(std::move(frozen));
          }
          temporal_plans.push_back(plan);
          continue;
        }
        if (effect.type == EffectType::deflicker) {
          // A symmetric window around the current frame, which is captured too so
          // its guide is reused once it becomes a neighbour.
          double strength = effect.deflicker.strength, window = effect.deflicker.window;
          for (const auto& map : effect.parameter_maps) {
            if (map.property == "deflicker.strength") strength = std::max({strength, map.support, map.support_maximum});
            if (map.property == "deflicker.window") window = std::max({window, map.support, map.support_maximum});
          }
          int reach = deflicker_window_frames(window);
          if (quality_ == EvaluationQuality::interactive) reach = std::min(reach, 2);
          if (strength <= 0 || !has_effect_opacity(effect)) continue;
          if (requests.size() + std::size_t(2 * reach + 1) > 512) { limited = true; continue; }
          effect.temporal_identity = std::make_shared<const std::uint8_t>(0);
          effect.temporal_frame = frame;
          for (int offset = -reach; offset <= reach; ++offset) {
            const double time = frame + offset;
            if (time >= start && time <= document.timeline(item.artboard_owner).playback_end)
              requests.push_back({&item, &effect, time, 0,
                  is_layer ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt});
          }
          continue;
        }
        if (effect.type == EffectType::nan_cleanup) {
          // Previous/Next Frame repairs a defect from the same pixel of the adjacent frames.
          if (effect.nan_cleanup.method != NanCleanupMethod::frames) continue;
          if (requests.size() + 2 > 512) { limited = true; continue; }
          effect.temporal_identity = std::make_shared<const std::uint8_t>(0);
          effect.temporal_frame = frame;
          for (const int offset : {-1, 1}) {
            const double time = frame + offset;
            if (time >= start && time <= document.timeline(item.artboard_owner).playback_end)
              requests.push_back({&item, &effect, time, 0,
                  is_layer ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt});
          }
          continue;
        }
        if (effect.type == EffectType::color_simplify || effect.type == EffectType::edge_smoothing ||
            effect.type == EffectType::ink_lines) {
          if (effect.type == EffectType::edge_smoothing && (!edge_smoothing_temporal_capture_ ||
              !edge_smoothing_parameter_applies(effect.edge_smoothing, "edge_smoothing.temporal_stability"))) continue;
          const double stability = effect.type == EffectType::edge_smoothing ? effect.edge_smoothing.temporal_stability
              : effect.type == EffectType::ink_lines ? effect.ink_lines.temporal_stability : effect.color_simplify.temporal_stability;
          if (effect.type == EffectType::ink_lines) {
            // Ink Lines agrees strokes over a symmetric window. The current frame is
            // captured too, so its strokes are reused once it becomes a neighbour.
            double support = stability;
            for (const auto& map : effect.parameter_maps)
              if (map.property == "ink_lines.temporal_stability") support = std::max({support, map.support, map.support_maximum});
            const int reach = ink_lines_temporal_reach(support, quality_ == EvaluationQuality::interactive);
            if (reach <= 0 || !has_effect_opacity(effect)) continue;
            if (requests.size() + std::size_t(2 * reach + 1) > 512) { limited=true; continue; }
            effect.temporal_identity=std::make_shared<const std::uint8_t>(0);
            effect.temporal_frame = frame;
            for (int offset = -reach; offset <= reach; ++offset) {
              const double time = frame + offset;
              if (time >= start && time <= document.timeline(item.artboard_owner).playback_end)
                requests.push_back({&item,&effect,time,0,
                    is_layer ? std::optional{layer_scopes[index-scene_.items.size()]} : std::nullopt});
            }
            continue;
          }
          if (stability<=0 || frame<=start || !has_effect_opacity(effect)) continue;
          if (requests.size()>=512) { limited=true; continue; }
          effect.temporal_identity=std::make_shared<const std::uint8_t>(0);
          requests.push_back({&item,&effect,std::max(start,frame-1),0,
              is_layer ? std::optional{layer_scopes[index-scene_.items.size()]} : std::nullopt});
          continue;
        }
        const bool motion_blur = effect.type == EffectType::motion_blur;
        if (!motion_blur && frame <= start) continue;
        std::size_t copies{};
        const auto schedule = [&](double time, double age) {
          if (requests.size() >= 512) { limited = true; return false; }
          requests.push_back({&item, &effect, time, age, is_layer
              ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt});
          ++copies;
          return true;
        };
        if (motion_blur) {
          // Object motion needs one input to move. Object + deformation can also replay the
          // whole input of a Combined layer as it was at each snapshot time (FX-012c).
          bool whole_input{};
          if (is_layer) {
            const auto& scope = scene_.paint_scopes[layer_scopes[index - scene_.items.size()]];
            const auto* group = document.find_group(scope.owner);
            const bool individual = group && group->filter_layer == FilterLayerMode::per_object &&
                scope.end == scope.begin + 1;
            whole_input = !individual && effect.motion_blur_mode == MotionBlurMode::deformation;
            if (!individual && !whole_input) {
              warn(item.owner, "Motion Blur requires an individual input: use FX layer Per Object mode");
              continue;
            }
          }
          const double shutter = effect.motion_blur_override ? effect.motion_blur_shutter
              : document.timeline(item.artboard_owner).shutter_angle;
          if (shutter == 0) continue;
          const double duration = shutter / 360.0;
          if (effect.motion_blur_mode == MotionBlurMode::deformation) {
            const bool stacked = effect.motion_blur_rendering == MotionBlurRendering::anchored;
            // One Anchored copy is the current object, with no temporal trail.
            if (stacked && effect.motion_blur_samples == 1) continue;
            DeformationPlan plan;
            plan.owner = &item;
            plan.effect = &effect;
            if (is_layer) plan.filter_scope = layer_scopes[index - scene_.items.size()];
            plan.whole_input = whole_input;
            plan.frame = frame;
            plan.begin = frame + duration * (effect.motion_blur_alignment - 1) / 2;
            plan.duration = duration;
            // Anchored at 0% is one centred exposure, as in Object motion.
            plan.copies = stacked && effect.motion_blur_alignment != 0;
            deformation_plans.push_back(std::move(plan));
            continue;
          }
          const bool anchored = effect.motion_blur_rendering == MotionBlurRendering::anchored;
          // One Anchored copy is the current object, with no temporal trail.
          if (anchored && effect.motion_blur_samples == 1) continue;
          const double center = frame + duration * effect.motion_blur_alignment * (anchored ? 1.0 : 0.5);
          const double begin = center - duration / 2;
          // Never truncate one exposure partway: a budget overflow bypasses this
          // effect with a warning instead of changing its shutter or brightness.
          const double strength = std::abs(effect.motion_blur_alignment);
          const bool core = effect.motion_blur_rendering == MotionBlurRendering::anchored && strength > 0;
          const auto near_count = core ? static_cast<std::size_t>(effect.motion_blur_samples - 1) : 0;
          const auto taps = core ? anchored_taps : effect.motion_blur_samples;
          if (requests.size() + taps > 512 ||
              (core && core_requests.size() + near_count * taps > 2048)) {
            limited = true; continue;
          }
          if (core) effect.motion_blur_layers.resize(near_count);
          for (std::int32_t i = 0; i < taps; ++i) {
            schedule(begin + duration * (i + 0.5) / taps, 0);
            if (core) for (std::size_t layer = 0; layer < near_count; ++layer) {
              if (strength == 1 && layer == 0) continue;
              const double u = static_cast<double>(layer) / near_count;
              const double layer_center = frame + effect.motion_blur_alignment * duration * u;
              const double width = duration * (1 - strength + strength * u);
              const double time = layer_center + width * ((i + 0.5) / taps - 0.5);
              core_requests.push_back({&item, &effect, time, -1.0 - layer, is_layer
                  ? std::optional{layer_scopes[index - scene_.items.size()]} : std::nullopt});
            }
          }
          if (core && strength == 1)
            effect.motion_blur_layers[0].push_back({{}, {}, {}, 1, 0});
        } else if (!effect.echo_distance_mode) {
          for (std::int32_t i = 1; i <= effect.echo_copies; ++i) {
            const double time = frame - i * effect.echo_interval;
            if (time < start || !schedule(time, static_cast<double>(i) / effect.echo_copies)) break;
          }
        } else if (effect.echo_max_distance >= effect.echo_spacing) {
          // Distance scans only sampled intent transforms; geometry is evaluated
          // at copy crossings, not every quarter frame along the motion path.
          Document motion = document;
          auto position = [&](double time) -> std::optional<Point> {
            apply_animation_samples(motion, sample_animation_frame(document, time),
                                    document.mutation_revision(), {});
            const auto world = motion.world_matrix(item.owner);
            if (!world) return std::nullopt;
            return transform_point(*world, {});
          };
          auto previous = position(frame);
          double traveled{}, next_distance = effect.echo_spacing, previous_time = frame;
          while (previous && previous_time > start && next_distance <= effect.echo_max_distance &&
                 copies < 128 && scan_budget > 0 && requests.size() < 512) {
            --scan_budget;
            const double time = std::max(start, previous_time - 0.25);
            const auto current = position(time);
            if (!current) break;
            const double length = std::hypot(current->x - previous->x, current->y - previous->y);
            while (length > 1.0e-9 && next_distance <= traveled + length &&
                   next_distance <= effect.echo_max_distance && copies < 128) {
              const double fraction = (next_distance - traveled) / length;
              if (!schedule(previous_time + fraction * (time - previous_time),
                            next_distance / effect.echo_max_distance)) break;
              next_distance += effect.echo_spacing;
            }
            traveled += length;
            previous = current;
            previous_time = time;
          }
          if ((scan_budget == 0 || copies == 128 || requests.size() == 512) &&
              previous_time > start && next_distance <= effect.echo_max_distance) limited = true;
        }
      }
    }
    if (has_echo && !is_layer) echo_items.push_back(index);
  }

  // The owner's motion at a shutter time, relative to its current pose, for owners whose
  // movement needs no scene evaluation.
  std::optional<double> motion_time;
  std::optional<FrameDocument> motion_document;
  // Graph-, Layout-, constraint- and simulation-driven owners: their sampled documents
  // would omit those drivers, so the shutter integrates the published motion instead.
  const auto published_sample = [&](const EchoRequest& request) -> std::optional<AffineTransform> {
    const auto& current = request.filter_scope
        ? scene_.items[scene_.paint_scopes[*request.filter_scope].begin] : *request.owner;
    const bool own_source = current.source.text().empty() || current.owner == current.source;
    const auto* timed = frame_context_ && frame_context_->frame == frame ? frame_context_ : nullptr;
    if (timed && timed->motion && !current.generated_instance && own_source)
      if (const auto record = timed->motion(current.owner); record && !record->keyed) {
        const auto* board = document.owning_artboard(current.owner);
        const double fps = board ? board->timeline.fps : document.timeline().fps;
        const auto at_rest = inverse(record->world), inv = inverse(current.world_matrix);
        if (at_rest && inv && fps > 0) {
          const auto sampled = compose(extrapolate_object_motion(*record, (request.frame - frame) / fps),
                                       compose(*at_rest, current.world_matrix));
          return request.filter_scope ? compose(sampled, *inv) : compose(*inv, sampled);
        }
      }
    return std::nullopt;
  };
  // Ordinary authored shapes need only their animated affine, read from one sampled
  // document per shutter time. Ask in time order: only the last document is kept.
  const auto keyed_sample = [&](const EchoRequest& request) -> std::optional<AffineTransform> {
    const auto& current = request.filter_scope
        ? scene_.items[scene_.paint_scopes[*request.filter_scope].begin] : *request.owner;
    const bool own_source = current.source.text().empty() || current.owner == current.source;
    const bool authored_shape = document.find_primitive(current.owner) || document.find_path(current.owner);
    if (!authored_shape || current.generated_instance || !own_source || current.continuous_blend_owner ||
        !animation_document_ ||
        animation_document_->world_matrix(current.owner) != std::optional{current.world_matrix})
      return std::nullopt;
    if (motion_time != request.frame) {
      motion_document = sampled_document_at_frame(document, request.frame,
          document.mutation_revision() + 1, {});
      motion_time = request.frame;
    }
    const auto sampled = (*motion_document)->world_matrix(current.owner);
    const auto inv = inverse(current.world_matrix);
    if (!sampled || !inv) return std::nullopt;
    return request.filter_scope ? compose(*sampled, *inv) : compose(*inv, *sampled);
  };
  const auto transform_sample = [&](const EchoRequest& request) {
    const auto published = published_sample(request);
    return published ? published : keyed_sample(request);
  };
  // Temporal stages are stripped from every captured input. They are disabled before source
  // evaluation too, so their Field maps are not rebuilt for each pose.
  auto source_bypass=effect_compare_targets_;
  for (const auto& definition:document.appearance.style_definitions()) for (const auto& fx:definition.effects)
    if (fx.type != EffectType::auto_gain && fx.type != EffectType::edge_smoothing && temporal_effect(fx.type)) source_bypass.push_back({definition.id,fx.id});
  // Every evaluator of another time shares this evaluator's sources, quality and view.
  const auto prepare_history = [&](RectangleEvaluator& history, std::vector<EffectSelection> unused) {
    // Historical snapshots already strip temporal FX before replay. A final
    // mask-source capture must not recursively request that same history.
    history.mask_temporal_capture_ = false;
    history.edge_smoothing_temporal_capture_ = false;
    history.history_unused_effects_ = std::move(unused);
    history.set_effect_compare_targets(source_bypass);
    history.image_pixels_ = image_pixels_;
    // A cache lane's own decoders: its paired-frame memo already holds the
    // previous frame, and parallel lanes never contend for the shared decoder.
    history.playback_video_readers_ = playback_video_readers_;
    history.video_analysis_stop_ = video_analysis_stop_;
    history.image_trace_cache_ = image_trace_cache_;
    history.image_trace_source_capture_ = image_trace_source_capture_;
    history.exact_video_requests_ = quality_ == EvaluationQuality::preview && !PlaybackCache::on_worker();
    history.appearance_probe_renderer_ = appearance_probe_renderer_;
    history.sound_audio_ = sound_audio_; history.data_tables_ = data_tables_;
    history.output_fonts_ = output_fonts_;
    history.available_font_families_ = available_font_families_;
    history.font_environment_generation_ = font_environment_generation_;
    history.set_quality(quality_);
    (void)history.set_view_scale(view_scale_);
  };
  requests.insert(requests.end(), core_requests.begin(), core_requests.end());
  if (!requests.empty()) {
    if (!echo_evaluator_) echo_evaluator_ = std::make_shared<RectangleEvaluator>();
    auto& history = *echo_evaluator_;
    // Captures truncate at the requested stage, so later stages of a style that
    // only requesters wear never reach a sample (e.g. Erode/Dilate after Color
    // Simplify): skip them and their Field maps. Layer captures keep every stage.
    std::vector<EffectSelection> unused;
    if (std::ranges::none_of(requests, [](const EchoRequest& r) { return r.filter_scope.has_value(); }))
      for (const auto& definition : document.appearance.style_definitions()) {
        std::optional<std::size_t> last;
        for (std::size_t i = 0; i < definition.effects.size(); ++i) {
          const auto& entry = definition.effects[i];
          if (!std::ranges::any_of(requests, [&](const EchoRequest& r) { return r.effect->effect == entry.id; })) continue;
          last = i;
          // An FX Graph member's input can come from any member listed after it: keep the
          // whole graph (docs/features/fx-graph.md, section 16).
          if (entry.group && fx_graph_container_of(definition.effects, entry))
            for (std::size_t k = i + 1; k < definition.effects.size(); ++k)
              if (definition.effects[k].group == entry.group) last = k;
        }
        if (!last || *last + 1 == definition.effects.size()) continue;
        const bool requesters_only = std::ranges::all_of(scene_.items, [&](const DrawItem& item) {
          const bool wears = std::ranges::any_of(item.style_program, [&](const auto& style) { return style.definition == definition.id; });
          return !wears || (!item.filter_input && std::ranges::any_of(requests, [&](const EchoRequest& r) { return r.owner == &item; }));
        });
        if (requesters_only)
          for (std::size_t i = *last + 1; i < definition.effects.size(); ++i) unused.push_back({definition.id, definition.effects[i].id});
      }
    prepare_history(history, std::move(unused));
    // Evaluate each distinct historical frame once, sharing it across every
    // requested object/effect. Only selected samples survive, never full scenes.
    std::stable_sort(requests.begin(), requests.end(), [](const auto& a, const auto& b) {
      return a.frame > b.frame;
    });
    std::optional<double> previous_time;
    bool previous_temporal_shift{};
    const auto capture = [&](const EchoRequest& request) {
      if (request.effect->type == EffectType::video_denoise && video_analysis_stop_.stop_requested()) {
        request.effect->denoise_pending = true;
        return;
      }
      // Generated occurrences still use the full identity-matched scene path below.
      if (request.effect->type == EffectType::motion_blur)
        if (const auto relative = transform_sample(request)) {
          append_motion_blur_sample(request, *relative);
          return;
        }
      const bool temporal_shift = request.effect->type == EffectType::temporal_shift || request.effect->type == EffectType::auto_gain || request.effect->type == EffectType::color_simplify || request.effect->type == EffectType::edge_smoothing || request.effect->type == EffectType::ink_lines || request.effect->type == EffectType::video_denoise || request.effect->type == EffectType::deflicker || request.effect->type == EffectType::nan_cleanup;
      if (previous_time != request.frame || previous_temporal_shift != temporal_shift) {
        const auto revision = std::max(history.document_revision_ + 1,
                                       document.mutation_revision() + 1);
        auto sampled = sampled_document_at_frame(document, request.frame, revision, {},true).scratch();
        auto sampled_bypass = source_bypass;
        for (const auto& definition : sampled.appearance.style_definitions()) for (const auto& fx : definition.effects)
          if (fx.type == EffectType::auto_gain && fx.auto_gain.use_reference_frame)
            sampled_bypass.push_back({definition.id,fx.id});
        history.set_effect_compare_targets(std::move(sampled_bypass));
        const ScopedEffectCompare comparing(sampled, history.effect_compare_targets_);
        const ScopedEffectCompare unused_stages(sampled, history.history_unused_effects_, false, true);
        history.subtree_cache_.clear();
        history.clone_member_cache_.clear();
        history.instance_overlays_.clear();
        history.structural_revision_ = 0;
        const auto evaluated = temporal_shift
            ? history.evaluate_frame(document, request.frame, artboard, context_) : history.evaluate(sampled, artboard, context_);
        if (evaluated.warning) warn(request.owner->owner, std::string(request.effect->type == EffectType::auto_gain ? "Auto Gain reference: " : temporal_shift ? "Temporal Shift source: " : "Echo history: ") + evaluated.warning->detail);
        previous_time = request.frame; previous_temporal_shift = temporal_shift;
      }
      if (request.effect->type == EffectType::motion_blur) {
        const auto& current = request.filter_scope
            ? scene_.items[scene_.paint_scopes[*request.filter_scope].begin] : *request.owner;
        const auto at = std::ranges::find_if(history.scene_.items, [&](const DrawItem& candidate) {
          return matching_echo_item(current, candidate);
        });
        const auto inv = inverse(current.world_matrix);
        if (at != history.scene_.items.end() && inv) {
          const auto relative = request.filter_scope ? compose(at->world_matrix, *inv)
                                                     : compose(*inv, at->world_matrix);
          append_motion_blur_sample(request, relative);
        } else {
          // Missing/generated identities contribute unchanged current input,
          // keeping the exposure normalized and independent of sample order.
          append_motion_blur_sample(request, {});
          warn(current.owner, "Motion Blur sample unavailable; current transform retained");
        }
        return;
      }
      if (request.filter_scope) {
        const auto& current = scene_.paint_scopes[*request.filter_scope];
        const auto found = std::ranges::find_if(history.scene_.paint_scopes, [&](const auto& scope) {
          return scope.filter_layer && scope.owner == current.owner &&
              (current.end - current.begin != 1 ||
               (scope.begin < scope.end && matching_echo_item(
                   scene_.items[current.begin], history.scene_.items[scope.begin])));
        });
        if (found != history.scene_.paint_scopes.end()) {
          const auto input = historical_filter_input(history.scene_,
              static_cast<std::size_t>(found - history.scene_.paint_scopes.begin()), *request.effect);
          if (temporal_shift) append_temporal_sample(request, &input);
          else append_echo_sample(request, input);
        } else if (temporal_shift) {
          append_temporal_sample(request, nullptr);
        }
        return;
      }
      const auto at = std::ranges::find_if(history.scene_.items, [&](const DrawItem& candidate) {
        return matching_echo_item(*request.owner, candidate);
      });
      if (temporal_shift)
        append_temporal_sample(request, at == history.scene_.items.end() ? nullptr : &*at);
      else if (at != history.scene_.items.end() && at->paint_visible && at->path)
        append_echo_sample(request, *at);
    };
    for (const auto& request : requests) capture(request);
    std::size_t sampled_count = requests.size();
    bool refining = true;
    while (refining && sampled_count < 512) {
      refining = false;
      for (auto plan : temporal_plans) {
        const auto next = refine_temporal_shift(*plan.effect, quality_, view_scale_);
        if (!next) continue;
        plan.frame = *next; capture(plan); ++sampled_count; refining = true;
        if (sampled_count == 512) break;
      }
    }
  }
  if (deformation_plans.empty()) {
    deformation_evaluator_.reset();
  } else {
    // This evaluator is only ever stepped through frames, like a scrub: between two snapshot
    // times it re-evaluates what changed, not the artboard.
    if (!deformation_evaluator_) deformation_evaluator_ = std::make_shared<RectangleEvaluator>();
    auto& history = *deformation_evaluator_;
    deformation_quality_ = quality_;
    prepare_history(history, {});
    const auto budget = plan_deformation_budget(deformation_plans, quality_ == EvaluationQuality::interactive);
    if (budget.reduced)
      warn(deformation_plans.front().owner->owner, "Motion Blur: deformation steps reduced");

    const auto capture_snapshot = [&](const DeformationPlan& plan) {
      DeformationSnapshot snapshot;
      snapshot.evaluated = true;
      const DrawItem* found{};
      std::shared_ptr<DrawItem> copy;
      if (plan.filter_scope) {
        const auto& current = scene_.paint_scopes[*plan.filter_scope];
        const auto scope = std::ranges::find_if(history.scene_.paint_scopes, [&](const auto& candidate) {
          if (!candidate.filter_layer || candidate.owner != current.owner) return false;
          // A Combined layer is its one scope; a Per Object layer has one scope per input.
          return plan.whole_input || (candidate.begin < candidate.end && matching_echo_item(
              scene_.items[current.begin], history.scene_.items[candidate.begin]));
        });
        if (scope == history.scene_.paint_scopes.end()) return snapshot;
        if (!plan.whole_input) found = &history.scene_.items[scope->begin];
        copy = std::make_shared<DrawItem>(historical_filter_input(history.scene_,
            static_cast<std::size_t>(scope - history.scene_.paint_scopes.begin()), *plan.effect));
      } else {
        const auto at = std::ranges::find_if(history.scene_.items, [&](const DrawItem& candidate) {
          return matching_echo_item(*plan.owner, candidate);
        });
        if (at == history.scene_.items.end() || !at->paint_visible) return snapshot;
        found = &*at;
        copy = std::make_shared<DrawItem>(*at);
      }
      if (!truncate_echo_input(*copy, *plan.effect)) return snapshot;
      if (found) snapshot.world = found->world_matrix;
      snapshot.item = std::move(copy);
      return snapshot;
    };
    std::vector<std::vector<DeformationSnapshot>> snapshots(deformation_plans.size());
    for (std::size_t index = 0; index < deformation_plans.size(); ++index)
      snapshots[index].resize(deformation_plans[index].times.size());
    for (const double time : budget.times) {
      const auto evaluated = history.evaluate_frame(document, time, artboard, context_);
      if (evaluated.warning)
        warn(deformation_plans.front().owner->owner, "Motion Blur snapshot: " + evaluated.warning->detail);
      for (std::size_t index = 0; index < deformation_plans.size(); ++index) {
        const auto& plan = deformation_plans[index];
        for (std::size_t step = 0; step < plan.times.size(); ++step)
          if (plan.times[step] == time) snapshots[index][step] = capture_snapshot(plan);
      }
    }
    // Transform samples for the taps, asked in time order so one sampled document per time
    // serves every plan.
    struct PoseRequest {
      double time;
      std::size_t plan;
      std::size_t index;
      bool step;
    };
    std::vector<DeformationPoses> poses(deformation_plans.size());
    std::vector<PoseRequest> pose_requests;
    for (std::size_t index = 0; index < deformation_plans.size(); ++index) {
      const auto& plan = deformation_plans[index];
      const auto taps = plan.copies ? 0 : static_cast<std::size_t>(plan.effect->motion_blur_samples);
      poses[index].taps.resize(taps);
      // A copy stands at its snapshot's pose, and an FX layer's canvas-space picture is
      // moved from its own.
      const bool step_poses = plan.copies || plan.filter_scope;
      if (step_poses) poses[index].steps.resize(plan.times.size());
      // A whole layer input has no owner to sample: its entries stay empty.
      if (plan.whole_input) continue;
      for (std::size_t tap = 0; tap < taps; ++tap)
        pose_requests.push_back({plan.begin + plan.duration * (static_cast<double>(tap) + 0.5) /
            static_cast<double>(taps), index, tap, false});
      if (!step_poses) continue;
      for (std::size_t step = 0; step < plan.times.size(); ++step)
        pose_requests.push_back({plan.times[step], index, step, true});
    }
    std::ranges::stable_sort(pose_requests, {}, &PoseRequest::time);
    for (const auto& wanted : pose_requests) {
      const auto& plan = deformation_plans[wanted.plan];
      const EchoRequest request{plan.owner, plan.effect, wanted.time, 0, plan.filter_scope};
      // Where the taps sit at snapshot times, keyed movement is read from the snapshot. A
      // step left without one (over budget) still needs its own sample.
      const bool at_snapshot = deformation_taps_at_snapshots(plan);
      const bool missing = at_snapshot && wanted.time != plan.frame &&
          !snapshots[wanted.plan][wanted.index].evaluated;
      auto& slots = wanted.step ? poses[wanted.plan].steps : poses[wanted.plan].taps;
      slots[wanted.index] = at_snapshot && !missing ? published_sample(request) : transform_sample(request);
    }
    for (std::size_t index = 0; index < deformation_plans.size(); ++index) {
      const auto& plan = deformation_plans[index];
      const auto& current = plan.filter_scope && !plan.whole_input
          ? scene_.items[scene_.paint_scopes[*plan.filter_scope].begin] : *plan.owner;
      const Rect input = motion_blur_input_bounds({plan.owner, plan.effect, 0, 0, plan.filter_scope});
      if (plan.copies) append_deformation_copies(plan, current, input, snapshots[index], poses[index]);
      else append_deformation_exposure(plan, current, input, snapshots[index], poses[index]);
    }
  }
  const auto qualify_denoise = [&](auto& styles) {
    for (auto& style : styles) for (auto& effect : style.effects) {
      if (effect.type != EffectType::video_denoise || !effect.denoise_input) continue;
      std::ranges::sort(effect.temporal_samples, {}, &EvaluatedTemporalSample::frame);
      std::vector<VideoProvenance> accepted;
      std::erase_if(effect.temporal_samples, [&](auto& sample) {
        if (!sample.source.item) { effect.denoise_pending = true; return true; }
        auto provenance = video_input_provenance(*sample.source.item, &document, quality_ == EvaluationQuality::final || PlaybackCache::on_worker(), video_analysis_stop_);
        if (!provenance.exact) effect.denoise_pending = true;
        if (!independent_video_inputs(*effect.denoise_input, provenance) ||
            std::ranges::any_of(accepted, [&](const auto& p) { return !independent_video_inputs(p, provenance); })) {
          effect.denoise_limited = !effect.denoise_input->contributors.empty(); return true;
        }
        provenance.aggregated = true;
        auto captured = std::make_shared<DrawItem>(*sample.source.item);
        captured->video_provenance = std::make_shared<const VideoProvenance>(provenance);
        sample.source.item = std::move(captured);
        accepted.push_back(provenance); return false;
      });
    }
  };
  for (auto& item : scene_.items) qualify_denoise(item.style_program);
  for (auto& item : layer_items) qualify_denoise(item.style_program);
  for (const auto& plan : temporal_plans)
    std::ranges::sort(plan.effect->temporal_samples, {}, &EvaluatedTemporalSample::frame);
  const auto keep_identities = [&](DrawItem& item) {
    for (auto& style : item.style_program)
      for (auto& effect : style.effects) keep_temporal_identity(document, item, effect, frame);
  };
  for (auto& item : scene_.items) keep_identities(item);
  for (auto& item : layer_items) keep_identities(item);
  // Retain exact frozen captures; a provisional one is captured again next time.
  for (auto& frozen : frozen_plans) {
    const auto& samples = frozen.plan.effect->temporal_samples;
    const bool exact = std::ranges::all_of(samples, [](const auto& sample) {
      return !sample.source.item || temporal_capture_exact(*sample.source.item);
    });
    if (!exact || samples.size() > frozen_temporal_sample_limit) {
      frozen_temporal_.erase(frozen.key);
      continue;
    }
    frozen_temporal_[frozen.key] = {document.id(), document.render_revision(), quality_, view_scale_,
        std::move(frozen.times), samples};
  }
  std::erase_if(frozen_temporal_, [&](const auto& entry) { return !frozen_seen.contains(entry.first); });
  if (datamosh_state_) std::erase_if(datamosh_state_->entries,[&](auto& bucket) {
    std::erase_if(bucket.second,[&](const auto& entry) {return entry.pass!=datamosh_state_->pass;});
    return bucket.second.empty();
  });
  for (auto& item : scene_.items) update_motion_blur_bounds(item, false);
  for (std::size_t i = 0; i < layer_items.size(); ++i)
    scene_.paint_scopes[layer_scopes[i]].filters = std::move(layer_items[i].style_program);
  // Child Echo bounds also feed parent Filter Layers, not only Echo owned by
  // the layer itself. Recompute from the fully sampled scene inside-out.
  for (std::size_t i = scene_.paint_scopes.size(); i-- > 0;) {
    auto& scope = scene_.paint_scopes[i];
    std::optional<Rect> input;
    const auto add = [&](Rect b) { input = input ? united(*input,b) : b; };
    for (std::size_t item = scope.begin; item < scope.end; ++item) {
      update_appearance_visual_bounds(scene_.items[item]);
      add(scene_.items[item].visual_bounds);
    }
    for (std::size_t child = i + 1; child < scene_.paint_scopes.size(); ++child) {
      const auto& nested = scene_.paint_scopes[child];
      if (nested.begin >= scope.end) break;
      if (nested.end <= scope.end) add(nested.visual_bounds);
    }
    scope.input_bounds = input.value_or(Rect{});
    if (scope.filter_layer) {
      auto owner = filter_echo_owner(scene_, scope);
      update_motion_blur_bounds(owner, true);
      scope.filters = std::move(owner.style_program);
    }
    scope.visual_bounds = scope.input_bounds;
    if (scope.filter_layer && std::ranges::any_of(scope.filters, [](const auto& style) {
      return std::ranges::any_of(style.effects, [](const auto& fx) { return fx.type == EffectType::temporal_shift && fx.temporal_ready; });
    })) bind_effect_fields(eval_context(), animation_document_ ? *animation_document_ : document, scope, quality_, true);
    for (const auto& style : scope.filters)
      for (const auto& fx : style.effects)
        scope.visual_bounds = effect_visual_bounds(scope.visual_bounds,fx,{});
    if (scope.filter_layer && std::ranges::any_of(scope.filters, [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& fx) {
            return fx.enabled && temporal_effect(fx.type, fx.auto_gain.use_reference_frame);
          });
        })) add_bounds(trail_bounds,scope.visual_bounds);
  }
  std::unordered_set<Uuid> dirty_scopes;
  for (const auto index : echo_items) {
    auto& item = scene_.items[index];
    if (std::ranges::any_of(item.style_program, [](const auto& style) {
      return std::ranges::any_of(style.effects, [](const auto& fx) { return fx.type == EffectType::temporal_shift && fx.temporal_ready; });
    })) bind_effect_fields(eval_context(), animation_document_ ? *animation_document_ : document, item, quality_, true);
    update_appearance_visual_bounds(item);
    add_bounds(trail_bounds, item.visual_bounds);
    if (std::ranges::find(scene_.dirty_item_indices, index) == scene_.dirty_item_indices.end())
      scene_.dirty_item_indices.push_back(index);
    for (const auto& scope : item.composite_scopes) dirty_scopes.insert(scope.object);
  }
  // Echo can change while the current object is stationary. Include every
  // sibling in its isolated composite even when ordinary evaluation was clean.
  for (std::size_t i = 0; i < scene_.items.size() && !dirty_scopes.empty(); ++i) {
    const auto& item = scene_.items[i];
    if (std::ranges::any_of(item.composite_scopes, [&](const auto& scope) {
          return dirty_scopes.contains(scope.object);
        })) {
      add_bounds(result.dirty_region, item.visual_bounds);
      if (std::ranges::find(scene_.dirty_item_indices, i) == scene_.dirty_item_indices.end())
        scene_.dirty_item_indices.push_back(i);
    }
  }
  if (limited) warn(document.id(), "Temporal FX budget reached (128 samples/effect, 512 capture + 2048 progressive samples/frame, 8192 Echo scan steps); excess temporal FX bypassed");
  if (echo_previous_bounds_) add_bounds(result.dirty_region, *echo_previous_bounds_);
  if (trail_bounds) add_bounds(result.dirty_region, *trail_bounds);
  if (echo_previous_bounds_ || trail_bounds) {
    scene_.paint_identity = std::make_shared<const std::uint8_t>(0);
    scene_.dirty_region = result.dirty_region;
    ++scene_.generation;
  }
  echo_previous_bounds_ = trail_bounds;
  if (!trail_bounds) echo_evaluator_.reset();
}
} // namespace vecto::core
