#include "camera_track_matching.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/platform/environment.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace vecto::core {
namespace {
// Each matched frame against the 6 before it and 5 wider steps (dune clip, 2026-11-29: with
// these the incremental solve registers every frame; COLMAP's sequential default of 10 adds
// time, not frames). Matched frames are about 1/15 s apart, so 32 steps is about two seconds.
constexpr std::array<std::uint32_t, 11> kOffsets{1, 2, 3, 4, 5, 6, 8, 12, 16, 24, 32};
// Fewer verified matches than this: the pair is not trusted (COLMAP's two-view minimum).
constexpr std::size_t kMinPairInliers = 15;
// A pair with fewer verified matches ends the frame's window: wider steps would match fewer still.
constexpr std::size_t kStopInliers = 100;
// Matched frames per second of footage.
constexpr double kMatchedFramesPerSecond = 15;

struct Union final {
  std::vector<std::uint32_t> parent;
  std::vector<std::vector<std::uint32_t>> frames;  // per root: its matched frames, ascending

  std::uint32_t root(std::uint32_t id) {
    while (parent[id] != id) {
      parent[id] = parent[parent[id]];
      id = parent[id];
    }
    return id;
  }
};
} // namespace

std::vector<FeatureTrack> join_feature_tracks(std::span<const std::uint32_t> keypoints,
                                              std::span<const FeaturePairMatches> pairs, std::size_t min_frames) {
  std::vector<std::uint32_t> first_id(keypoints.size() + 1, 0);
  for (std::size_t f = 0; f < keypoints.size(); ++f) first_id[f + 1] = first_id[f] + keypoints[f];
  const auto total = first_id.back();
  Union sets;
  sets.parent.resize(total);
  std::iota(sets.parent.begin(), sets.parent.end(), 0U);
  sets.frames.resize(total);
  for (std::uint32_t f = 0; f < keypoints.size(); ++f)
    for (auto id = first_id[f]; id < first_id[f + 1]; ++id) sets.frames[id] = {f};
  for (const auto& pair : pairs) {
    if (pair.first >= keypoints.size() || pair.second >= keypoints.size() || pair.first == pair.second) continue;
    for (const auto& match : pair.matches) {
      if (match[0] >= keypoints[pair.first] || match[1] >= keypoints[pair.second]) continue;
      auto a = sets.root(first_id[pair.first] + match[0]);
      auto b = sets.root(first_id[pair.second] + match[1]);
      if (a == b) continue;
      auto& fa = sets.frames[a];
      auto& fb = sets.frames[b];
      // A track holds one keypoint per frame: a match joining two tracks seen on one frame is skipped.
      std::size_t i{}, j{};
      bool shared = false;
      while (i < fa.size() && j < fb.size() && !shared) {
        if (fa[i] == fb[j]) shared = true;
        else if (fa[i] < fb[j]) ++i;
        else ++j;
      }
      if (shared) continue;
      if (fa.size() < fb.size()) std::swap(a, b);
      std::vector<std::uint32_t> joined;
      joined.reserve(sets.frames[a].size() + sets.frames[b].size());
      std::ranges::merge(sets.frames[a], sets.frames[b], std::back_inserter(joined));
      sets.frames[a] = std::move(joined);
      sets.frames[b] = {};
      sets.parent[b] = a;
    }
  }
  std::vector<std::int64_t> track_of(total, -1);
  std::vector<FeatureTrack> tracks;
  for (std::uint32_t f = 0; f < keypoints.size(); ++f) {
    for (auto id = first_id[f]; id < first_id[f + 1]; ++id) {
      const auto r = sets.root(id);
      if (sets.frames[r].size() < std::max<std::size_t>(min_frames, 2)) continue;
      if (track_of[r] < 0) {
        track_of[r] = std::int64_t(tracks.size());
        tracks.emplace_back();
      }
      // Frames are visited in order, so every track's entries stay sorted by frame.
      tracks[std::size_t(track_of[r])].push_back({f, id - first_id[f]});
    }
  }
  return tracks;
}

std::vector<FeaturePairMatches> confirmed_feature_matches(std::span<const std::uint32_t> keypoints,
                                                          std::span<const FeaturePairMatches> pairs,
                                                          std::size_t confirmations) {
  constexpr auto none = std::numeric_limits<std::uint32_t>::max();
  const auto key = [](std::uint32_t first, std::uint32_t second) { return (std::uint64_t(first) << 32) | second; };
  // Per pair, both directions: the keypoint each keypoint was matched to.
  std::vector<std::vector<std::uint32_t>> forward(pairs.size()), backward(pairs.size());
  std::unordered_map<std::uint64_t, std::size_t> index;
  for (std::size_t p = 0; p < pairs.size(); ++p) {
    const auto& pair = pairs[p];
    if (pair.first >= pair.second || pair.second >= keypoints.size()) continue;
    index.emplace(key(pair.first, pair.second), p);
    forward[p].assign(keypoints[pair.first], none);
    backward[p].assign(keypoints[pair.second], none);
    for (const auto& match : pair.matches) {
      if (match[0] >= keypoints[pair.first] || match[1] >= keypoints[pair.second]) continue;
      forward[p][match[0]] = match[1];
      backward[p][match[1]] = match[0];
    }
  }
  // The keypoints of frame `to` the keypoints of frame `from` were matched to (null: not a pair).
  const auto partners = [&](std::uint32_t from, std::uint32_t to) -> const std::vector<std::uint32_t>* {
    const auto at = index.find(from < to ? key(from, to) : key(to, from));
    if (at == index.end()) return nullptr;
    return from < to ? &forward[at->second] : &backward[at->second];
  };
  std::vector<FeaturePairMatches> confirmed;
  confirmed.reserve(pairs.size());
  std::vector<std::size_t> agree;
  for (const auto& pair : pairs) {
    if (pair.first >= pair.second || pair.second >= keypoints.size()) continue;
    // Third frames matched to both: within the widest offset of each.
    agree.assign(pair.matches.size(), 0);
    std::size_t thirds{};
    const auto from = pair.second > kOffsets.back() ? pair.second - kOffsets.back() : 0U;
    const auto to = std::min<std::size_t>(keypoints.size() - 1, std::size_t(pair.first) + kOffsets.back());
    for (auto third = from; third <= to; ++third) {
      if (third == pair.first || third == pair.second) continue;
      const auto* first_third = partners(pair.first, third);
      const auto* third_second = partners(third, pair.second);
      if (!first_third || !third_second) continue;
      ++thirds;
      for (std::size_t m = 0; m < pair.matches.size(); ++m) {
        const auto [a, b] = pair.matches[m];
        if (a >= first_third->size()) continue;
        const auto c = (*first_third)[a];
        if (c < third_second->size() && (*third_second)[c] == b) ++agree[m];
      }
    }
    // A pair with fewer third frames needs every one of them (none: nothing to check against).
    const auto needed = std::min(confirmations, thirds);
    auto& kept = confirmed.emplace_back();
    kept.first = pair.first;
    kept.second = pair.second;
    for (std::size_t m = 0; m < pair.matches.size(); ++m)
      if (agree[m] >= needed) kept.matches.push_back(pair.matches[m]);
  }
  return confirmed;
}

std::vector<FeatureTrack> budget_feature_tracks(std::vector<FeatureTrack> tracks, std::size_t frames, std::size_t per_frame,
                                                const std::function<bool(const FeatureTrack&)>& seeded) {
  std::vector<bool> priority(tracks.size(), false);
  for (std::size_t i = 0; i < tracks.size(); ++i) priority[i] = seeded && seeded(tracks[i]);
  std::vector<std::size_t> order(tracks.size());
  std::iota(order.begin(), order.end(), std::size_t{});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
    if (tracks[a].size() != tracks[b].size()) return tracks[a].size() > tracks[b].size();
    return priority[a] && !priority[b];
  });
  std::vector<std::size_t> held(frames, 0);
  std::vector<FeatureTrack> kept;
  for (const auto i : order) {
    auto& track = tracks[i];
    const bool needed =
        std::ranges::any_of(track, [&](const auto& entry) { return entry[0] < frames && held[entry[0]] < per_frame; });
    if (!needed) continue;
    for (const auto& entry : track)
      if (entry[0] < frames) ++held[entry[0]];
    kept.push_back(std::move(track));
  }
  return kept;
}

namespace {
// VECTO_CAMERA_MATCH_DUMP=<folder>: the verified pairs as pairs.txt ("first second count" then one
// "a b" line per match), for checking the matches outside Vecto (out/tracker-bench/fe).
void dump_pairs(const std::vector<FeaturePairMatches>& pairs) {
  const auto folder = vecto::platform::environment_value("VECTO_CAMERA_MATCH_DUMP");
  if (!folder || folder->empty()) return;
  std::ofstream file(std::filesystem::path(*folder) / "pairs.txt");
  for (const auto& pair : pairs) {
    file << pair.first << ' ' << pair.second << ' ' << pair.matches.size() << '\n';
    for (const auto& match : pair.matches) file << match[0] << ' ' << match[1] << '\n';
  }
}
} // namespace

void dump_camera_keypoints(std::size_t frame, std::span<const float> positions) {
  const auto folder = vecto::platform::environment_value("VECTO_CAMERA_MATCH_DUMP");
  if (!folder || folder->empty()) return;
  std::ofstream file(std::filesystem::path(*folder) / ("keypoints-" + std::to_string(frame) + ".txt"));
  for (std::size_t i = 0; i + 1 < positions.size(); i += 2) file << positions[i] << ' ' << positions[i + 1] << '\n';
}

std::uint32_t camera_match_step(double frame_seconds) noexcept {
  if (!(frame_seconds > 0)) return 1;
  return std::max<std::uint32_t>(1, std::uint32_t(std::lround(1 / (frame_seconds * kMatchedFramesPerSecond))));
}

std::span<const std::uint32_t> camera_match_offsets() noexcept { return kOffsets; }

struct CameraFeatureMatching::State final {
  std::vector<std::unique_ptr<FeatureMatcher>> matchers;
  const MotionAnalyzer* analyzer{};
  mutable std::mutex mutex;
  std::condition_variable changed;
  std::deque<std::uint32_t> queued;
  std::vector<std::shared_ptr<const FeatureSet>> sets;  // released once no later frame matches them
  std::vector<std::uint32_t> counts;
  std::vector<bool> done;
  std::size_t unfinished{}, released{}, active{}, pairs_matched{};
  std::vector<FeaturePairMatches> pairs;
  std::exception_ptr error;
  bool closing{};
  double seconds{};
  std::vector<std::jthread> threads;

  void run(FeatureMatcher& matcher, std::stop_token stop) {
    for (;;) {
      std::uint32_t index{};
      std::shared_ptr<const FeatureSet> next;
      {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return closing || !queued.empty() || stop.stop_requested() || error; });
        if (queued.empty() || stop.stop_requested() || error) return;
        index = queued.front();
        queued.pop_front();
        next = sets[index];
        ++active;
      }
      const auto began = std::chrono::steady_clock::now();
      std::vector<FeaturePairMatches> found;
      std::size_t matched{};
      try {
        for (const auto offset : kOffsets) {
          if (offset > index) break;
          std::shared_ptr<const FeatureSet> earlier;
          {
            std::lock_guard lock(mutex);
            earlier = sets[index - offset];
          }
          if (!earlier || !earlier->size() || !next->size()) break;
          auto pair = verified(matcher, *earlier, *next);
          ++matched;
          // Matches only thin out with distance: once a pair is weak, wider steps add nothing.
          const bool weak = pair.matches.size() < kStopInliers;
          pair.first = index - offset;
          pair.second = index;
          if (!pair.matches.empty()) found.push_back(std::move(pair));
          if (weak) break;
        }
      } catch (...) {
        std::lock_guard lock(mutex);
        if (!error) error = std::current_exception();
        --active;
        changed.notify_all();
        return;
      }
      std::lock_guard lock(mutex);
      seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
      pairs_matched += matched;
      for (auto& pair : found) pairs.push_back(std::move(pair));
      done[index] = true;
      while (unfinished < done.size() && done[unfinished]) ++unfinished;
      // No unfinished frame reaches further back than the widest offset.
      for (; released + kOffsets.back() < unfinished; ++released) sets[released].reset();
      --active;
      changed.notify_all();
    }
  }

  FeaturePairMatches verified(FeatureMatcher& matcher, const FeatureSet& a, const FeatureSet& b) const {
    FeaturePairMatches pair;
    const auto matches = matcher.match(a, b);
    if (matches.size() < kMinPairInliers) return pair;
    std::vector<Point> pa, pb;
    pa.reserve(matches.size());
    pb.reserve(matches.size());
    std::vector<FeatureMatch> usable;
    const auto ignored = [](const FeatureSet& set, std::uint32_t i) { return i < set.ignored.size() && set.ignored[i]; };
    for (const auto& m : matches) {
      if (ignored(a, m.first) || ignored(b, m.second)) continue;
      usable.push_back(m);
      pa.push_back({a.positions[2 * m.first], a.positions[2 * m.first + 1]});
      pb.push_back({b.positions[2 * m.second], b.positions[2 * m.second + 1]});
    }
    if (usable.size() < kMinPairInliers) return pair;
    const auto inliers = analyzer->epipolar_inliers(pa, pb, kCameraMatchEpipolarPx);
    if (std::size_t(std::ranges::count(inliers, true)) < kMinPairInliers) return pair;
    for (std::size_t i = 0; i < usable.size(); ++i)
      if (inliers[i]) pair.matches.push_back({usable[i].first, usable[i].second});
    return pair;
  }
};

CameraFeatureMatching::CameraFeatureMatching(std::vector<std::unique_ptr<FeatureMatcher>> matchers, const MotionAnalyzer& analyzer)
    : state_(std::make_shared<State>()) {
  if (matchers.empty() || std::ranges::any_of(matchers, [](const auto& m) { return !m; }))
    throw std::invalid_argument("Camera Track needs a feature matcher");
  state_->matchers = std::move(matchers);
  state_->analyzer = &analyzer;
  for (auto& matcher : state_->matchers)
    state_->threads.emplace_back([state = state_.get(), m = matcher.get()](std::stop_token stop) { state->run(*m, stop); });
}

CameraFeatureMatching::~CameraFeatureMatching() {
  {
    std::lock_guard lock(state_->mutex);
    state_->closing = true;
  }
  for (auto& thread : state_->threads) thread.request_stop();
  state_->changed.notify_all();
  cancel();
  for (auto& thread : state_->threads)
    if (thread.joinable()) thread.join();
}

void CameraFeatureMatching::add(std::shared_ptr<const FeatureSet> features) {
  std::lock_guard lock(state_->mutex);
  if (state_->error) std::rethrow_exception(state_->error);
  state_->queued.push_back(std::uint32_t(state_->sets.size()));
  state_->counts.push_back(std::uint32_t(features->size()));
  state_->sets.push_back(std::move(features));
  state_->done.push_back(false);
  state_->changed.notify_all();
}

std::vector<FeatureTrack> CameraFeatureMatching::finish(std::stop_token stop, const std::function<void(const Progress&)>& progress) {
  const std::stop_callback cancel_on_stop(stop, [this] { cancel(); });
  std::unique_lock lock(state_->mutex);
  state_->closing = true;
  state_->changed.notify_all();
  const auto finished = [&] { return state_->error || (state_->queued.empty() && !state_->active) || stop.stop_requested(); };
  while (!finished()) {
    if (progress) {
      const Progress now{state_->unfinished, state_->sets.size(), state_->pairs_matched};
      lock.unlock();
      progress(now);
      lock.lock();
    }
    state_->changed.wait_for(lock, std::chrono::milliseconds(250), finished);
  }
  if (state_->error) std::rethrow_exception(state_->error);
  if (stop.stop_requested()) return {};
  // Shorter steps first: their matches are the most reliable, so they form the tracks' spine.
  auto pairs = std::move(state_->pairs);
  std::ranges::stable_sort(pairs, {}, [](const FeaturePairMatches& p) { return p.second - p.first; });
  const auto counts = state_->counts;
  lock.unlock();
  dump_pairs(pairs);
  return join_feature_tracks(counts, confirmed_feature_matches(counts, pairs, kCameraMatchConfirmations),
                             kCameraMatchMinFrames);
}

void CameraFeatureMatching::cancel() noexcept {
  for (auto& matcher : state_->matchers)
    if (matcher) matcher->cancel();
}

CameraFeatureMatching::Progress CameraFeatureMatching::progress() const {
  std::lock_guard lock(state_->mutex);
  return {state_->unfinished, state_->sets.size(), state_->pairs_matched};
}

double CameraFeatureMatching::seconds() const {
  std::lock_guard lock(state_->mutex);
  return state_->seconds;
}
} // namespace vecto::core
