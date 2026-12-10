// Temporal Shift shares Echo's identity-matched, pre-stage scene capture. This
// file owns only continuous-time scheduling/refinement, never playback history.
std::size_t temporal_sample_limit(EvaluationQuality quality) {
  return quality == EvaluationQuality::interactive ? 24 : quality == EvaluationQuality::preview ? 64 : 128;
}
// Matches the renderer's floor(x + 0.5) rounding, including negative halves.
double temporal_whole_frames(double frames) {
  return std::floor(frames + .5);
}
#include "temporal_shift_motion.inc"

bool plan_temporal_shift(const Document& document, const EchoRequest& plan, double frame,
    EvaluationQuality quality, double view_scale, std::vector<EchoRequest>& requests) {
  auto& effect = *plan.effect;
  const auto& timeline = document.timeline(plan.owner->artboard_owner);
  double low = effect.temporal_shift.offset, high = low;
  for (const auto& map : effect.parameter_maps) {
    if (map.property == "temporal_shift.offset") { low = map.support_minimum; high = map.support_maximum; }
  }
  // Offsets become scene frames. Without crossfade the renderer rounds each
  // offset to a whole frame, so only whole-frame offsets need sources.
  const auto& settings = effect.temporal_shift;
  const double frames_per_unit = settings.units == TemporalShiftUnits::seconds ? timeline.fps : 1.;
  low *= frames_per_unit;
  high *= frames_per_unit;
  const bool snap = !settings.crossfade;
  if (snap) {
    low = temporal_whole_frames(low);
    high = temporal_whole_frames(high);
  }
  // Freeze replaces the current time with Freeze At; without crossfade that
  // base is a whole frame too, so every pixel still shows one source frame.
  double base = temporal_shift_base_frame(settings, frame, timeline.fps);
  if (snap && settings.freeze) base = temporal_whole_frames(base);
  if (low == 0 && high == 0 && base == frame) return true;
  effect.temporal_identity = std::make_shared<const std::uint8_t>(0);
  effect.temporal_frame = base; effect.temporal_fps = timeline.fps;
  effect.temporal_start = timeline.playback_start; effect.temporal_end = timeline.playback_end;
  double begin = base + low, end = base + high;
  const auto boundary = settings.boundary;
  if (boundary == TemporalBoundary::hold || boundary == TemporalBoundary::transparent) {
    if (boundary == TemporalBoundary::transparent && (end < timeline.playback_start || begin > timeline.playback_end)) {
      effect.temporal_ready = true; return true;
    }
    begin = std::clamp(begin, double(timeline.playback_start), double(timeline.playback_end));
    end = std::clamp(end, double(timeline.playback_start), double(timeline.playback_end));
  } else if (begin == end) {
    begin = end = *temporal_source_frame(begin, timeline.playback_start, timeline.playback_end, boundary);
  } else if (begin < timeline.playback_start || end > timeline.playback_end) {
    begin = timeline.playback_start; end = timeline.playback_end;
  }
  std::vector<double> times{begin};
  if (snap && end > begin) {
    // Whole-frame sources only. A range wider than the sample budget is seeded
    // evenly; refinement then adds whole frames where the source changes.
    const auto span = std::llround(std::floor(end - begin + 1.e-6));
    const auto limit = std::int64_t(temporal_sample_limit(quality));
    const auto count = span < limit ? span : std::max<std::int64_t>(limit / 2, 8);
    for (std::int64_t i = 1; i <= count; ++i)
      times.push_back(begin + double(span * i / count));
  } else if (end > begin) {
    // Seed across the interval before adaptive refinement so stationary endpoints
    // do not hide intermediate motion. Actual keys also anchor short events.
    for (int i = 1; i <= 8; ++i) times.push_back(std::lerp(begin, end, i / 8.));
    for (const auto& track : document.composed_read_animation_tracks()) if (track.enabled)
      for (const auto& key : track.keys) if (key.frame > begin && key.frame <= end) {
        if (times.size() + 2 > temporal_sample_limit(quality)) break;
        times.push_back(key.frame);
        times.push_back(std::nextafter(key.frame, begin));
      }
  }
  std::ranges::sort(times);
  times.erase(std::unique(times.begin(), times.end()), times.end());
  if (prepare_temporal_motion(document,plan,times,quality,view_scale)) {
    effect.temporal_ready=true;return true;
  }
  if (requests.size() + times.size() > 512) return false;
  effect.temporal_ready = true;
  for (const auto time : times) requests.push_back({plan.owner, plan.effect, time, 0, plan.filter_scope});
  return true;
}

// A capture is exact when none of its source pixels are still provisional.
bool temporal_capture_exact(const DrawItem& item) {
  if (item.image_pending) return false;
  if (item.filter_input)
    for (const auto& child : item.filter_input->items) if (!temporal_capture_exact(child)) return false;
  return true;
}

// Frozen captures retained across frames hold at most this many source samples:
// enough for Freeze Frame with or without a narrow Time Offset Field.
constexpr std::size_t frozen_temporal_sample_limit = 16;

// Places retained frozen samples in the current owner space, as append_temporal_sample does.
void restore_temporal_samples(const EchoRequest& plan, const std::vector<EvaluatedTemporalSample>& samples) {
  auto& effect = *plan.effect;
  effect.temporal_samples.clear();
  const auto owner_inverse = inverse(plan.owner->world_matrix);
  for (auto sample : samples) {
    if (sample.source.item && owner_inverse) {
      sample.source.to_owner = compose(*owner_inverse, sample.source.item->world_matrix);
      sample.source.owner_bounds = transformed_bounds(sample.source.item->visual_bounds, *owner_inverse);
    }
    effect.temporal_samples.push_back(std::move(sample));
  }
}

void append_temporal_sample(const EchoRequest& request, const DrawItem* historical) {
  if (historical && request.effect->type == EffectType::auto_gain)
    for (const auto& style : historical->style_program) for (const auto& effect : style.effects)
      if (effect.effect == request.effect->effect && effect.tag == request.effect->tag) {
        request.effect->auto_gain_reference_maps = effect.parameter_maps;
      }
  EvaluatedTemporalSample sample; sample.frame = request.frame;
  if (historical && historical->paint_visible) {
    auto copy = std::make_shared<DrawItem>(*historical);
    const auto owner_inverse = inverse(request.owner->world_matrix);
    if (owner_inverse && truncate_echo_input(*copy, *request.effect)) {
      sample.source.to_owner = compose(*owner_inverse, copy->world_matrix);
      sample.source.owner_bounds = transformed_bounds(copy->visual_bounds, *owner_inverse);
      sample.source.item = std::move(copy);
    }
  }
  request.effect->temporal_samples.push_back(std::move(sample));
}

double temporal_item_change(const DrawItem& a, const DrawItem& b, double scale, double frames) {
  double difference{};
  const auto corners = [](const DrawItem& item) {
    const auto& r = item.local_bounds; const auto& m = item.world_matrix;
    std::array<Point, 4> points{{{r.x,r.y},{r.x+r.width,r.y},{r.x,r.y+r.height},{r.x+r.width,r.y+r.height}}};
    for (auto& p : points) p = {m.a*p.x+m.c*p.y+m.tx, m.b*p.x+m.d*p.y+m.ty};
    return points;
  };
  const auto first = corners(a), second = corners(b);
  for (std::size_t i = 0; i < first.size(); ++i)
    difference = std::max(difference, std::hypot(first[i].x-second[i].x, first[i].y-second[i].y)*scale);
  if (a.path != b.path || a.appearance_program != b.appearance_program ||
      a.appearance_layers != b.appearance_layers || a.style_program != b.style_program || a.image_pixels != b.image_pixels ||
      !same_video_retime(a.video_retime, b.video_retime))
    difference = std::max(difference, frames * 8);
  if (a.filter_input && b.filter_input) {
    if (a.filter_input->items.size() != b.filter_input->items.size()) difference = std::max(difference, frames * 16);
    else for (std::size_t i = 0; i < a.filter_input->items.size(); ++i)
      difference = std::max(difference, temporal_item_change(a.filter_input->items[i], b.filter_input->items[i], scale, frames));
  }
  return difference;
}

std::optional<double> refine_temporal_shift(EvaluatedEffect& effect, EvaluationQuality quality, double scale) {
  auto& samples = effect.temporal_samples;
  std::ranges::sort(samples, {}, &EvaluatedTemporalSample::frame);
  if (samples.size() >= temporal_sample_limit(quality)) return {};
  double largest = quality == EvaluationQuality::interactive ? 4 : quality == EvaluationQuality::preview ? 1.5 : .5;
  std::optional<double> result;
  const bool snap = !effect.temporal_shift.crossfade;
  for (std::size_t i = 1; i < samples.size(); ++i) {
    const auto& a = samples[i-1]; const auto& b = samples[i];
    const double distance = b.frame-a.frame;
    if (distance < 1.e-6) continue; // Authored Step transitions remain discontinuities.
    // Snapped sources are whole frames apart; adjacent frames cannot be refined.
    if (snap && distance < 2 - 1.e-6) continue;
    double change{};
    if (a.source.item && b.source.item) change = temporal_item_change(*a.source.item, *b.source.item, scale, distance);
    else if (bool(a.source.item) != bool(b.source.item)) change = distance * 16;
    if (change > largest) {
      largest = change;
      result = snap ? a.frame + std::floor(std::round(distance) / 2) : std::midpoint(a.frame, b.frame);
    }
  }
  return result;
}
