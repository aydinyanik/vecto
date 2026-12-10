#include "vecto/core/motion_bake.hpp"
#include "vecto/core/animation_motion_features.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace vecto::core {
namespace {
struct BakeFailure { std::string message; bool cancelled{}; };
struct Work {
  MotionBakeResult& result; std::stop_token stop;
  std::size_t frames{}, keys{}, generated{};
  void check() const { if (stop.stop_requested()) throw BakeFailure{"Bake cancelled", true}; }
  double sample(const AnimationTrack& track, double frame) {
    check();
    if (++result.samples > kMotionBakeSampleLimit) throw BakeFailure{"Bake sample budget exceeded; convert a smaller selection"};
    const auto value = sample_track(track, frame);
    if (!value || !std::holds_alternative<double>(*value) || !std::isfinite(std::get<double>(*value)))
      throw BakeFailure{"Motion has a non-finite sample"};
    return std::get<double>(*value);
  }
};
struct Range {
  double first{}, last{};
  double low{std::numeric_limits<double>::infinity()}, high{-std::numeric_limits<double>::infinity()};
};
AnimationTrack bake_track(const AnimationTrack& source, const std::vector<Uuid>& requested,
    Work& work, MotionBakeTrackSummary& summary) {
  work.check(); const bool features = work.result.request.feature_aware;
  const double tolerance = features ? work.result.request.relative_tolerance : kMotionBakeRelativeTolerance;
  if (source.keys.size() < 2 || source.keys.size() > kMotionBakeKeyLimit)
    throw BakeFailure{"Track is empty or exceeds the bake key budget"};
  std::unordered_map<std::string, std::size_t> indices;
  for (std::size_t i = 0; i < source.keys.size(); ++i) { work.check(); indices.emplace(source.keys[i].id.text(), i); }
  std::vector<bool> marked(source.keys.size() - 1); std::deque<std::size_t> pending;
  const auto mark = [&](std::size_t i) { if (!marked[i]) { marked[i] = true; pending.push_back(i); } };
  for (const auto& id : requested) {
    work.check(); const auto at = indices.find(id.text());
    if (at == indices.end() || at->second >= marked.size() ||
        (!source.keys[at->second].procedure && !source.keys[at->second].departure_procedure))
      throw BakeFailure{"Select intervals with active procedural motion"};
    mark(at->second);
  }
  const auto seeds = pending.size();
  while (!pending.empty()) {
    work.check(); const auto i = pending.front(); pending.pop_front();
    if (i && animation_tail_end(source, i - 1) > source.keys[i].frame) mark(i - 1);
    if (i + 1 < marked.size() && animation_tail_end(source, i) > source.keys[i + 1].frame) mark(i + 1);
  }
  std::vector<Range> ranges;
  for (std::size_t i = 0; i < marked.size(); ++i) {
    work.check(); if (!marked[i]) continue;
    const auto& a = source.keys[i]; const auto& b = source.keys[i + 1];
    if (!a.procedure && !a.departure_procedure && a.interpolation == AnimationInterpolation::step && a.value != b.value)
      throw BakeFailure{"A converted tail overlaps a Step jump; keep this motion procedural"};
    ++summary.intervals;
    if (!ranges.empty() && ranges.back().last == a.frame) ranges.back().last = b.frame;
    else ranges.push_back({a.frame, b.frame});
  }
  if (ranges.empty()) throw BakeFailure{"No motion intervals to bake"};
  // A tail after the last key plays only under Hold: Continue extends the final slope
  // and the repeating modes map those frames back into the keyed span, so extending
  // the bake there would move the repetition boundary (CORE-032).
  if (marked.back() && source.settings.after == AnimationExtrapolation::hold) {
    const double end = animation_tail_end(source, marked.size() - 1);
    if (end > source.keys.back().frame) {
      if (source.keys.back().procedure || source.keys.back().departure_procedure)
        throw BakeFailure{"The final key has dormant motion; remove it before extending the incoming tail"};
      ranges.back().last = features ? end : std::ceil(end);
      if (ranges.back().last - source.keys.back().frame < kAnimationKeyFrameGap)
        throw BakeFailure{"Tail boundary is closer than the 0.000001-frame key limit"};
    }
  }
  summary.linked_intervals = summary.intervals - seeds;
  summary.first = ranges.front().first; summary.last = ranges.back().last;
  for (const auto& range : ranges) {
    const double span = std::ceil(range.last - range.first);
    if (!std::isfinite(span) || span <= 0 || span > kMotionBakeFrameLimit)
      throw BakeFailure{"Bake exceeds 4096 frame cells; convert a smaller selection"};
    work.frames += static_cast<std::size_t>(span);
  }
  if (work.frames > kMotionBakeFrameLimit) throw BakeFailure{"Bake exceeds the bounded frame budget"};
  const auto range_at = [&](double frame) -> Range* {
    auto next = std::upper_bound(ranges.begin(), ranges.end(), frame, [](double f, const Range& r) { return f < r.first; });
    if (next == ranges.begin()) return nullptr;
    auto& range = *std::prev(next); return frame <= range.last ? &range : nullptr;
  };
  std::set<double> times;
  for (const auto& key : source.keys) times.insert(key.frame);
  std::map<double, AnimationKey> generated;
  const auto insert_time = [&](double frame, bool required) {
    work.check(); if (!range_at(frame)) return false;
    const double roundoff = std::min(kAnimationKeyFrameGap / 4,
        64 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::abs(frame)));
    const auto near = [&](double at) {
      const double gap = std::abs(at - frame);
      if (gap <= roundoff) return true;
      if (gap < kAnimationKeyFrameGap) {
        if (required) throw BakeFailure{"Distinct motion features are closer than the 0.000001-frame key limit"};
        return true;
      }
      return false;
    };
    const auto next = times.lower_bound(frame);
    if ((next != times.end() && near(*next)) || (next != times.begin() && near(*std::prev(next)))) return false;
    if (++work.generated > kMotionBakeFrameLimit || ++work.keys > kMotionBakeKeyLimit)
      throw BakeFailure{"Bake generated-key budget exceeded; convert a smaller selection"};
    times.insert(frame);
    generated.emplace(frame, AnimationKey{make_uuid_v7(), frame, work.sample(source, frame), AnimationInterpolation::spline});
    return true;
  };
  // Boundary identities must exist exactly before nearby landmarks are deduplicated.
  for (const auto& range : ranges) {
    (void)insert_time(range.first, true); (void)insert_time(range.last, true);
  }
  // Critical features are keys; oscillator phase probes are not mandatory diamonds.
  if (features) for (std::size_t i = 0; i < marked.size(); ++i) if (marked[i])
    visit_animation_motion_features(source, i, [&](double frame, bool, bool pin) { if (pin) (void)insert_time(frame, true); });
  if (!features) for (const auto& range : ranges)
    for (double frame = std::ceil(range.first); frame < range.last; frame += 1) (void)insert_time(frame, false);
  struct Probe { double frame, expected; Range* range; };
  std::vector<Probe> probes;
  const auto remember = [&](double frame, bool impact) {
    if (!features && impact && std::abs(frame - std::round(frame)) > 1e-7)
      throw BakeFailure{"Bounce impact falls between frames; choose feature-aware baking"};
    auto* range = range_at(frame); if (!range) return;
    const double value = work.sample(source, frame);
    range->low = std::min(range->low, value); range->high = std::max(range->high, value);
    probes.push_back({frame, value, range});
  };
  // Accuracy must not get weaker as the generated key count gets smaller.
  for (const auto& range : ranges) for (double a = range.first; a < range.last; a += 1) {
    const double b = std::min(a + 1, range.last);
    for (int part = 0; part <= 64; ++part) remember(std::lerp(a, b, part / 64.0), false);
  }
  for (std::size_t i = 0; i < marked.size(); ++i) if (marked[i])
    visit_animation_motion_features(source, i, [&](double frame, bool impact, bool) {
      remember(frame, impact); remember(frame - .0001, false); remember(frame + .0001, false);
    });
  auto frozen = source;
  for (std::size_t i = 0; i < frozen.keys.size(); ++i) {
    if (!((i && marked[i - 1]) || (i < marked.size() && marked[i]))) continue;
    auto& t = frozen.keys[i].tangents;
    if (t.mode == AnimationTangentMode::automatic) t.incoming = t.outgoing = animation_key_slope(source, i, false);
    t.mode = AnimationTangentMode::broken;
  }
  for (int pass = 0; pass < 64; ++pass) {
    work.check(); auto baked = frozen;
    for (const auto& [frame, key] : generated) baked.keys.push_back(key);
    std::ranges::sort(baked.keys, {}, &AnimationKey::frame);
    for (std::size_t i = 0; i < baked.keys.size(); ++i) {
      work.check(); auto& key = baked.keys[i]; auto* range = range_at(key.frame);
      if (!range) continue;
      const double value = std::get<double>(key.value);
      if (key.frame == range->last) continue;
      if (i + 1 == baked.keys.size() || baked.keys[i + 1].frame > range->last)
        throw BakeFailure{"Missing bake boundary; no keys were applied"};
      auto& next = baked.keys[i + 1];
      const double h = std::min(.001, (next.frame - key.frame) * .01);
      const auto slope = [&](double frame, double center, int direction) {
        const double a = work.sample(source, frame + direction * h) - center;
        const double b = work.sample(source, frame + direction * 2 * h) - center;
        return direction * (4 * a - b) / (2 * h);
      };
      key.procedure.reset(); key.departure_procedure.reset(); key.interpolation = AnimationInterpolation::spline;
      key.tangents.mode = next.tangents.mode = AnimationTangentMode::broken;
      key.tangents.outgoing = slope(key.frame, value, 1);
      next.tangents.incoming = slope(next.frame, std::get<double>(next.value), -1);
      key.tangents.outgoing_weight = next.tangents.incoming_weight = 1.0 / 3;
      key.tangents.outgoing_control.reset(); next.tangents.incoming_control.reset();
    }
    // Link smooth results before measuring approximation error. Keep true corners
    // and untouched exterior Bezier controls independent.
    for (std::size_t i = 0; i < baked.keys.size(); ++i) {
      auto& key = baked.keys[i];
      if (!range_at(key.frame)) continue;
      auto& tangents = key.tangents;
      if (tangents.incoming_control || tangents.outgoing_control) continue;
      if (i == 0) tangents.incoming = tangents.outgoing;
      if (i + 1 == baked.keys.size()) tangents.outgoing = tangents.incoming;
      const double scale = std::max({1.0, std::abs(tangents.incoming), std::abs(tangents.outgoing)});
      if (std::abs(tangents.incoming - tangents.outgoing) > 1e-5 * scale) continue;
      tangents.incoming = tangents.outgoing = std::midpoint(tangents.incoming, tangents.outgoing);
      tangents.mode = AnimationTangentMode::unified;
    }
    double worst{};
    std::map<double, std::pair<double, double>> refinements;
    const auto compare = [&](double frame, double expected, const Range* range) {
      const double actual = work.sample(baked, frame);
      const double scale = std::max(range->high - range->low, kMotionBakeAbsoluteTolerance / tolerance);
      const double relative = std::abs(expected - actual) / scale;
      if (!std::isfinite(relative)) throw BakeFailure{"Non-finite bake error"};
      worst = std::max(worst, relative);
      if (features && relative > tolerance) {
        const auto right = std::ranges::upper_bound(baked.keys, frame, {}, &AnimationKey::frame);
        if (right != baked.keys.begin() && right != baked.keys.end()) {
          auto& failure = refinements[std::prev(right)->frame];
          if (relative > failure.first) failure = {relative, frame};
        }
      }
    };
    for (const auto& probe : probes) compare(probe.frame, probe.expected, probe.range);
    if (features) for (std::size_t i = 0; i + 1 < baked.keys.size(); ++i) {
      const double a = baked.keys[i].frame, b = baked.keys[i + 1].frame;
      const auto* range = range_at(a); if (!range || a == range->last) continue;
      for (int part = 0; part <= 64; ++part) {
        const double frame = std::lerp(a, b, part / 64.0);
        compare(frame, work.sample(source, frame), range);
      }
    }
    if (worst <= tolerance) {
      summary.relative_probe_error = worst; summary.added_keys = generated.size();
      for (const auto& key : baked.keys) if (range_at(key.frame)) work.result.resulting_keys.push_back({source.id, key.id});
      return baked;
    }
    if (!features) throw BakeFailure{"Whole-frame splines exceed the 0.1% probe error limit; choose feature-aware baking"};
    bool inserted{};
    for (const auto& [cell, failure] : refinements) inserted |= insert_time(failure.second, true);
    if (!inserted) throw BakeFailure{"Probe error cannot be refined without moving an existing key"};
  }
  throw BakeFailure{"Adaptive bake refinement limit exceeded; convert a smaller selection"};
}
}  // namespace

MotionBakeResult prepare_motion_bake(MotionBakeRequest request, std::stop_token stop) {
  MotionBakeResult result; result.request = std::move(request);
  try {
    Work work{result, stop}; work.check();
    if (!std::isfinite(result.request.relative_tolerance) ||
        result.request.relative_tolerance < kMotionBakeMinRelativeTolerance ||
        result.request.relative_tolerance > kMotionBakeMaxRelativeTolerance)
      throw BakeFailure{"Bake error tolerance must be between 0.01% and 5%"};
    if (!result.request.error.empty()) throw BakeFailure{result.request.error};
    if (!result.request.source || result.request.intervals.empty() || result.request.intervals.size() > kMotionBakeFrameLimit)
      throw BakeFailure{"Select a bounded set of procedural intervals"};
    // Detaching the document's track COW vector copies untouched tracks too.
    for (const auto& track : result.request.source->container_animation_tracks()) {
      work.check();
      if (track.keys.size() > kMotionBakeKeyLimit - work.keys)
        throw BakeFailure{"Document animation exceeds the 65536-key bake safety budget"};
      work.keys += track.keys.size();
    }
    std::map<std::string, std::vector<Uuid>> grouped;
    for (const auto& ref : result.request.intervals) grouped[ref.track.text()].push_back(ref.key);
    std::vector<AnimationTrack> tracks;
    for (const auto& [id, refs] : grouped) {
      work.check(); const auto* track = result.request.source->find_container_animation_track(Uuid{id});
      if (!track || !track->enabled || track->value_type != AnimationValueType::number ||
          !animation_component_editable(*result.request.source, {track->owner, track->property}))
        throw BakeFailure{"Bake requires unlocked, enabled, editable numeric tracks"};
      MotionBakeTrackSummary summary; summary.track = track->id;
      tracks.push_back(bake_track(*track, refs, work, summary)); result.tracks.push_back(summary);
    }
    Document candidate = *result.request.source;
    if (!candidate.install_motion_bake(std::move(tracks), stop)) {
      work.check(); throw BakeFailure{"Baked keys failed document validation"};
    }
    work.check(); result.candidate = std::move(candidate);
  } catch (const BakeFailure& failure) { result.error = failure.message; result.cancelled = failure.cancelled; }
  catch (const std::exception& failure) { result.error = failure.what(); }
  catch (...) { result.error = "Motion bake preparation failed"; }
  return result;
}
}  // namespace vecto::core
