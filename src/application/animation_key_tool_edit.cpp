#include "animation_key_tool_edit.hpp"
#include "animation_key_simplify.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using Groups = std::unordered_map<Uuid, std::vector<std::size_t>>;
Groups group_keys(const Document& document, std::span<const TrackKeyRef> selected) {
  std::unordered_map<Uuid, std::unordered_set<Uuid>> wanted;
  for (const auto& ref : selected) wanted[ref.track].insert(ref.key);
  Groups groups;
  for (const auto& [id, keys] : wanted) {
    const auto* track = document.find_container_animation_track(id);
    if (!track) return {};
    auto& indices = groups[id]; indices.reserve(keys.size());
    for (std::size_t i = 0; i < track->keys.size(); ++i)
      if (keys.contains(track->keys[i].id)) indices.push_back(i);
    if (indices.size() != keys.size()) return {};
  }
  return groups;
}
bool procedural(const AnimationKey& key) { return key.procedure || key.departure_procedure; }
void explicit_tangents(const AnimationTrack& source, AnimationTrack& target, std::size_t i) {
  auto& t = target.keys[i].tangents;
  if (t.mode != AnimationTangentMode::automatic) return;
  t.mode = AnimationTangentMode::broken;
  t.incoming = animation_key_slope(source, i, true);
  t.outgoing = animation_key_slope(source, i, false);
}
void set_control(AnimationTrack& track, std::size_t i, bool incoming, Point control) {
  auto& t = track.keys[i].tangents;
  const double span = incoming ? (i ? track.keys[i].frame - track.keys[i - 1].frame : 0)
      : (i + 1 < track.keys.size() ? track.keys[i + 1].frame - track.keys[i].frame : 0);
  if (span <= 0) return;
  t.mode = AnimationTangentMode::broken;
  const double slope = control.x != 0 ? control.y / control.x : 0;
  const Point raw{std::abs(control.x) / span, control.y};
  if (incoming) { t.incoming = slope; t.incoming_weight = std::clamp(raw.x, 0.0, 1.0); t.incoming_control = raw; }
  else { t.outgoing = slope; t.outgoing_weight = std::clamp(raw.x, 0.0, 1.0); t.outgoing_control = raw; }
}
void amplify(const AnimationTrack& source, AnimationTrack& track, const std::vector<std::size_t>& indices,
    const AnimationKeyToolOptions& options) {
  const auto& first = source.keys[indices.front()]; const auto& last = source.keys[indices.back()];
  const double a = std::get<double>(first.value), b = std::get<double>(last.value);
  double mean{};
  for (auto i : indices) mean += std::get<double>(source.keys[i].value) / static_cast<double>(indices.size());
  const double slope = options.baseline == AnimationKeyBaseline::endpoint_line && last.frame > first.frame
      ? (b - a) / (last.frame - first.frame) : 0;
  for (auto i : indices) {
    auto& key = track.keys[i];
    const double base = options.baseline == AnimationKeyBaseline::mean ? mean
        : options.baseline == AnimationKeyBaseline::zero ? 0
        : options.baseline == AnimationKeyBaseline::custom ? options.baseline_value
        : a + (key.frame - first.frame) * slope;
    key.value = base + (std::get<double>(key.value) - base) * options.amount;
    auto& t = key.tangents;
    t.incoming = slope + (t.incoming - slope) * options.amount;
    t.outgoing = slope + (t.outgoing - slope) * options.amount;
    for (bool in : {true, false}) {
      auto& raw = in ? t.incoming_control : t.outgoing_control;
      if (raw) {
        const auto control = animation_key_control(source, i, in);
        raw->y = slope * control.x + (control.y - slope * control.x) * options.amount;
      }
    }
  }
}
void ease(const AnimationTrack& source, AnimationTrack& track, const std::vector<std::size_t>& indices,
    const AnimationKeyToolOptions& options) {
  for (auto i : indices) for (bool in : {true, false}) {
    if ((in && options.side == AnimationEaseSide::outgoing) || (!in && options.side == AnimationEaseSide::incoming)) continue;
    if ((in && i == 0) || (!in && i + 1 == track.keys.size())) continue;
    auto control = animation_key_control(source, i, in);
    const double span = in ? source.keys[i].frame - source.keys[i - 1].frame : source.keys[i + 1].frame - source.keys[i].frame;
    const double factor = control.x == 0 ? options.amount : std::min(options.amount, span / std::abs(control.x));
    control.x *= factor; control.y *= factor;
    set_control(track, i, in, control);
    if (!in) track.keys[i].interpolation = AnimationInterpolation::spline;
  }
}
void smooth(const AnimationTrack& source, AnimationTrack& track, const std::vector<std::size_t>& indices, double strength) {
  for (std::size_t k = 1; k + 1 < indices.size(); ++k) {
    const auto i = indices[k];
    if (indices[k - 1] + 1 != i || i + 1 != indices[k + 1]) continue;
    const auto& a = source.keys[i - 1]; const auto& b = source.keys[i + 1];
    const double target = std::lerp(std::get<double>(a.value), std::get<double>(b.value),
        (source.keys[i].frame - a.frame) / (b.frame - a.frame));
    track.keys[i].value = std::lerp(std::get<double>(source.keys[i].value), target, strength);
  }
  for (std::size_t k = 1; k + 1 < indices.size(); ++k) {
    const auto i = indices[k];
    if (indices[k - 1] + 1 != i || i + 1 != indices[k + 1]) continue;
    auto& t = track.keys[i].tangents;
    const double slope = (std::get<double>(track.keys[i + 1].value) - std::get<double>(track.keys[i - 1].value)) /
        (track.keys[i + 1].frame - track.keys[i - 1].frame);
    t.incoming = std::lerp(t.incoming, slope, strength);
    t.outgoing = std::lerp(t.outgoing, slope, strength);
    for (bool in : {true, false}) {
      auto& raw = in ? t.incoming_control : t.outgoing_control;
      if (raw) {
        const auto c = animation_key_control(source, i, in);
        raw->y = std::lerp(c.y, slope * c.x, strength);
      }
    }
  }
}
void match_loop(const AnimationTrack& source, AnimationTrack& track, const std::vector<std::size_t>& indices) {
  const auto first = indices.front(), last = indices.back();
  track.keys[last].value = track.keys[first].value;
  const auto out = animation_key_control(source, first, false);
  const auto in = animation_key_control(source, last, true);
  // A vertical/zero-length endpoint has no finite velocity: use a stationary seam.
  const double slope = out.x != 0 && in.x != 0 ? std::midpoint(out.y / out.x, in.y / in.x) : 0;
  for (auto i : {first, last}) {
    auto& t = track.keys[i].tangents;
    t.mode = AnimationTangentMode::unified; t.incoming = t.outgoing = slope;
    t.incoming_control.reset(); t.outgoing_control.reset();
    t.incoming_weight = t.outgoing_weight = 1.0 / 3.0;
  }
  track.keys[first].interpolation = AnimationInterpolation::spline;
  // The arrival interval must use the matched incoming tangent as well.
  if (std::ranges::find(indices, last - 1) != indices.end()) track.keys[last - 1].interpolation = AnimationInterpolation::spline;
}
void clamp_overshoot(const AnimationTrack& source, AnimationTrack& track, const std::vector<std::size_t>& indices) {
  for (auto i : indices) for (bool in : {true, false}) {
    if ((in && !i) || (!in && i + 1 == track.keys.size())) continue;
    const auto neighbor = in ? i - 1 : i + 1;
    const double v = std::get<double>(source.keys[i].value), n = std::get<double>(source.keys[neighbor].value);
    auto control = animation_key_control(source, i, in);
    control.y = std::clamp(v + control.y, std::min(v, n), std::max(v, n)) - v;
    set_control(track, i, in, control);
  }
}
bool accepts_eligible_tracks(AnimationKeyTool tool) {
  return tool == AnimationKeyTool::simplify || tool == AnimationKeyTool::match_loop;
}
ActionResult track_tool_available(const AnimationTrack& track, const std::vector<std::size_t>& indices,
    AnimationKeyTool tool) {
  if (track.value_type != AnimationValueType::number || animation_property_requires_step(track.property))
    return {false, "This tool requires continuous numeric tracks"};
  double tail_end = -1.0e9;
  std::size_t tail_cursor{};
  for (auto i : indices) {
    if (procedural(track.keys[i]) || (i && procedural(track.keys[i - 1])))
      return {false, "Bake or remove procedural motion before editing these curves"};
    for (; tail_cursor < i; ++tail_cursor)
      if (procedural(track.keys[tail_cursor])) tail_end = std::max(tail_end, animation_tail_end(track, tail_cursor));
    if (tail_end > track.keys[i].frame)
      return {false, "Bake the overlapping motion tail before editing these curves"};
  }
  if (tool == AnimationKeyTool::match_loop && (indices.size() < 2 || indices.back() - indices.front() + 1 != indices.size()))
    return {false, "Select a consecutive section of at least two keys on a numeric track"};
  if (tool == AnimationKeyTool::smooth || tool == AnimationKeyTool::simplify) {
    bool interior{};
    for (std::size_t k = 1; k + 1 < indices.size(); ++k)
      interior |= indices[k - 1] + 1 == indices[k] && indices[k] + 1 == indices[k + 1];
    if (!interior) return {false, tool == AnimationKeyTool::simplify
        ? "Select at least three consecutive keys on a numeric track" : "Select at least three consecutive keys per track"};
  }
  return {true, {}};
}
} // namespace

ActionResult animation_key_tool_available(const Document& document, std::span<const TrackKeyRef> selected, AnimationKeyTool tool) {
  const auto groups = group_keys(document, selected);
  ActionResult unavailable{false, "Select numeric keys first"};
  bool eligible{};
  for (const auto& [id, indices] : groups) {
    const auto state = track_tool_available(*document.find_container_animation_track(id), indices, tool);
    if (state.ok) eligible = true;
    else if (!accepts_eligible_tracks(tool)) return state;
    else unavailable = state;
  }
  return eligible ? ActionResult{true, {}} : unavailable;
}

ActionResult apply_animation_key_tool(Document& candidate, const Document& baseline,
    std::span<const TrackKeyRef> selected, AnimationKeyTool tool, const AnimationKeyToolOptions& options,
    std::vector<TrackKeyRef>& retained) {
  const auto available = animation_key_tool_available(baseline, selected, tool);
  if (!available.ok) return available;
  if (!std::isfinite(options.amount) || !std::isfinite(options.baseline_value) || options.amount < 0 ||
      (tool == AnimationKeyTool::smooth && options.amount > 1)) return {false, "Invalid curve tool setting"};
  std::vector<AnimationKeyEdit> edits;
  std::vector<TrackKeyRef> removed;
  std::size_t budget = 262144;
  for (const auto& [id, indices] : group_keys(baseline, selected)) {
    const auto& source = *baseline.find_container_animation_track(id);
    // Mini-playbar ranges include every visible channel, including one-key tracks.
    // Use the same eligibility decision for the control and its transaction.
    if (accepts_eligible_tracks(tool) && !track_tool_available(source, indices, tool).ok) continue;
    auto track = source;
    const bool neutral = ((tool == AnimationKeyTool::amplify || tool == AnimationKeyTool::ease) && options.amount == 1) ||
        (tool == AnimationKeyTool::smooth && options.amount == 0);
    if (!neutral) for (auto i : indices) explicit_tangents(source, track, i);
    if (!neutral) switch (tool) {
      case AnimationKeyTool::amplify: amplify(source, track, indices, options); break;
      case AnimationKeyTool::ease: ease(source, track, indices, options); break;
      case AnimationKeyTool::smooth: smooth(source, track, indices, options.amount); break;
      case AnimationKeyTool::match_loop: match_loop(source, track, indices); break;
      case AnimationKeyTool::clamp_overshoot: clamp_overshoot(source, track, indices); break;
      case AnimationKeyTool::simplify: {
        std::vector<Uuid> ids;
        for (auto i : indices) ids.push_back(source.keys[i].id);
        const auto result = simplify_animation_keys(source, track, ids, options.amount, budget);
        if (!result.ok) return result;
        if (track.keys.size() == source.keys.size()) track = source;
        break;
      }
    }
    auto key = track.keys.begin();
    for (auto i : indices) {
      const auto& original = source.keys[i];
      while (key != track.keys.end() && key->frame < original.frame) ++key;
      const TrackKeyRef ref{id, original.id};
      if (key == track.keys.end() || key->id != original.id) removed.push_back(ref);
      else edits.emplace_back(ref, key->frame, key->value, key->tangents, key->interpolation);
    }
  }
  if (!candidate.edit_animation_keys(edits, false, nullptr, &baseline) ||
      (!removed.empty() && !candidate.delete_animation_keys(removed)))
    return {false, "Curve edit rejected without mutation"};
  for (const auto& track : candidate.container_animation_tracks())
    if (!valid_animation_curve_time(track)) return {false, "Curve edit would reverse a tangent in time"};
  retained.assign(selected.begin(), selected.end());
  std::erase_if(retained, [&](const auto& ref) { return std::ranges::find(removed, ref) != removed.end(); });
  return {true, {}};
}
} // namespace vecto::core
