#include "camera_track_features.hpp"
#include "camera_track_matching.hpp"
#include "dense_cloud_frames.hpp"
#include "tracking_job_masks.hpp"
#include "tracking_prefetch.hpp"
#include "vecto/core/feature_matcher.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <future>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
namespace {
constexpr double kDisplayTolerance = 1e-6;
using Clock = std::chrono::steady_clock;
double since(Clock::time_point began) { return std::chrono::duration<double>(Clock::now() - began).count(); }
struct Live final {
  std::uint32_t track{};
  Point position;
  std::shared_ptr<const AnalysisReference> reference;
};

// The learned front end's per-run state (camera_track_matching.hpp): each matched frame's keypoint
// positions and the point tracker's samples of its seeded keypoints up to the next matched frame.
struct Matched final {
  std::vector<std::unique_ptr<FeatureMatcher>> extractors;
  std::unique_ptr<CameraFeatureMatching> matching;
  std::uint32_t step{1};
  std::vector<std::size_t> decoded;            // per matched frame: its decoded index
  std::vector<std::vector<float>> positions;   // per matched frame: keypoint x, y (source px)
  std::vector<std::unordered_map<std::uint32_t, std::vector<TrackObservation>>> continued;
};

// ALIKED's input: the frame reduced to kCameraMatchWidth (never enlarged).
FeatureMatcherFrame matcher_frame(const ImagePixels& image) {
  const auto width = std::min(image.width, kCameraMatchWidth);
  const auto height = std::max(1u, std::uint32_t(std::lround(double(image.height) * width / image.width)));
  auto reduced = dense_cloud_frame(image, width, height, true);
  return {width, height, std::move(reduced.rgb)};
}

// `found` in source px; keypoints on masked pixels or beyond the frame are marked ignored.
std::shared_ptr<FeatureSet> source_features(FeatureSet found, const ImagePixels& image, const AnalysisMask* mask) {
  auto set = std::make_shared<FeatureSet>(std::move(found));
  const double sx = double(image.width) / set->width, sy = double(image.height) / set->height;
  set->width = image.width;
  set->height = image.height;
  set->ignored.assign(set->size(), 0);
  for (std::size_t i = 0; i < set->size(); ++i) {
    const double x = set->positions[2 * i] * sx, y = set->positions[2 * i + 1] * sy;
    set->positions[2 * i] = float(x);
    set->positions[2 * i + 1] = float(y);
    const bool outside = !(x >= 0 && y >= 0 && x < image.width && y < image.height);
    const bool masked = !outside && mask && mask->width && mask->height &&
        mask->masked(int(x * mask->width / image.width), int(y * mask->height / image.height));
    set->ignored[i] = outside || masked;
  }
  return set;
}
} // namespace

double camera_feature_pattern(unsigned width, unsigned height) noexcept {
  // Smaller than a manual track's default (.0095): automatic features are corners, many per frame.
  return std::clamp(std::round(.006 * std::sqrt(double(width) * double(height))), 6., 32.);
}

CameraFeatureRun track_camera_features(const CameraTrackRequest& request, const std::vector<std::pair<double, int>>& display,
                                       std::stop_token stop, const std::function<void(const CameraFeatureProgress&)>& publish) {
  CameraFeatureRun run;
  if (display.empty()) throw std::runtime_error("The playback range shows no frame of this footage");
  const auto& source = request.intent.source;
  auto analyzer = make_motion_analyzer();
  analyzer->set_extra_lanes(static_cast<unsigned>(WorkPool::shared().lanes() - 1));
  analyzer->set_lens(request.intent.lens);
  std::shared_ptr<TrackingMaskFrames> masks;
  if (request.masks || request.auto_masks) {
    masks = std::make_shared<TrackingMaskFrames>(request.masks, display, request.auto_masks);
    analyzer->set_masks([masks](const ImagePixels& image) { return (*masks)(image); });
  }
  // The learned front end when a feature matcher is installed; otherwise corners tracked forward.
  std::optional<Matched> matched;
  if (feature_matcher_installed()) {
    matched.emplace();
    // Two processes of each kind: ALIKED (CPU) and LightGlue (GPU) calls are short, so two in flight
    // keep both busy.
    std::vector<std::unique_ptr<FeatureMatcher>> matchers;
    for (int i = 0; i < kCameraMatchProcesses; ++i) {
      matched->extractors.push_back(start_feature_matcher());
      matchers.push_back(start_feature_matcher());
      if (!matched->extractors.back() || !matchers.back()) throw std::runtime_error("The feature matcher could not start");
    }
    matched->matching = std::make_unique<CameraFeatureMatching>(std::move(matchers), *analyzer);
  }
  if (matched) {
    std::string offsets;
    for (const auto offset : camera_match_offsets()) offsets += (offsets.empty() ? "" : ",") + std::to_string(offset);
    run.algorithm = analyzer->provenance() + "; camera features: ALIKED-N16rot keypoints (" + std::to_string(kCameraMatchKeypoints) +
        " per matched frame at " + std::to_string(kCameraMatchWidth) + " px wide) matched by LightGlue against the matched frames " +
        offsets + " before, RANSAC fundamental check, tracks of at least " + std::to_string(kCameraMatchMinFrames) +
        " matched frames, point tracker between matched frames";
  } else {
    run.algorithm = analyzer->provenance() + "; camera features: min-eigenvalue corners in spatial buckets, forward only, minimum lifetime " +
        std::to_string(kCameraTrackMinLifetime);
  }
  const std::stop_callback cancel_matching(stop, [&matched] {
    if (!matched) return;
    for (auto& extractor : matched->extractors) extractor->cancel();
    matched->matching->cancel();
  });
  std::stop_source decoding;
  const std::stop_callback cancel(stop, [&decoding] { decoding.request_stop(); });
  struct StopDecoding final { std::stop_source& source; ~StopDecoding() { source.request_stop(); } } stop_decoding{decoding};
  auto reader = prefetch_analysis_frames(request.reader_source->make_job_reader(decoding.get_token()), decoding.get_token());
  if (!reader) throw std::runtime_error("This footage has no admitted exact CPU analysis reader");
  auto& timing = run.timing;
  const auto open = [&](double time) {
    const auto began = Clock::now();
    auto pixels = reader->frame(time);
    timing.decode += since(began);
    if (!pixels || !pixels->source_frame) throw std::runtime_error("Exact source-frame identity is unavailable");
    if (pixels->width != source.width || pixels->height != source.height || pixels->orientation != source.orientation ||
        pixels->pixel_aspect_num != source.aspect_num || pixels->pixel_aspect_den != source.aspect_den ||
        tracking_image_domain(*pixels).window != source.window)
      throw std::runtime_error("Tracking source domain changed");
    if (pixels->source_frame->stream != source.stream || pixels->source_frame->time_base_num != source.time_base_num ||
        pixels->source_frame->time_base_den != source.time_base_den) throw std::runtime_error("Tracking source stream or time base changed");
    return pixels;
  };
  const auto timeline_frame = [&](const SourceFrameId& frame) -> std::optional<int> {
    const auto at = std::ranges::lower_bound(display, frame.seconds() - kDisplayTolerance, {}, &std::pair<double, int>::first);
    if (at == display.end() || at->first >= frame.end_seconds() - kDisplayTolerance) return std::nullopt;
    return at->second;
  };
  const double pattern = camera_feature_pattern(source.width, source.height);
  const double size = std::sqrt(double(source.width) * double(source.height));
  const TrackingExtent pattern_box{pattern, pattern}, search_box{std::max(3 * pattern, std::round(.04 * size)), std::max(3 * pattern, std::round(.04 * size))};
  AnalysisFeatureRequest detect;
  detect.spacing = 2 * pattern + 2; detect.margin = pattern + 2;
  // About 64 buckets in the frame's aspect.
  detect.columns = std::max(1u, unsigned(std::lround(std::sqrt(64. * source.width / std::max(1u, source.height)))));
  detect.rows = std::max(1u, unsigned(std::lround(64. / detect.columns)));
  const auto target = std::size_t(request.intent.solve_settings.features);
  std::vector<std::vector<TrackObservation>> observations;
  std::vector<Live> live;
  std::vector<SourceFrameId> decoded;
  std::size_t frames{};
  const auto spawn = [&](const ImagePixels& image, bool refresh) {
    // New features where coverage thinned; every tenth frame also fills emptied buckets.
    const std::size_t want = live.size() < target * 9 / 10 ? target - live.size() : refresh ? target / 10 : 0;
    if (!want || live.size() >= target * 6 / 5) return;
    detect.count = want;
    detect.existing.clear();
    for (const auto& l : live) detect.existing.push_back(l.position);
    const auto began = Clock::now();
    const auto found = analyzer->detect_features(image, detect);
    timing.detect += since(began);
    for (const auto& p : found) {
      live.push_back({std::uint32_t(observations.size()), p, {}});
      observations.push_back({{*image.source_frame, p, 1.f, 0.f, true, false, false}});
    }
  };
  // The learned front end extracts ahead of the tracker: each matched frame's keypoints are found in
  // one of the extractor processes while the frames before it are tracked. A decoded frame is held
  // until the keypoints of its matched frame are in, so the look-ahead is one step per extractor.
  struct Pending final {
    std::size_t index{};
    std::future<std::shared_ptr<FeatureSet>> features;
  };
  std::deque<Pending> pending;
  std::deque<std::pair<std::size_t, std::shared_ptr<const ImagePixels>>> held;
  std::shared_ptr<const ImagePixels> tracked;  // the last frame the point tracker reached
  std::size_t extracted{}, total{};
  const auto submit = [&](const std::shared_ptr<const ImagePixels>& image, std::size_t index) {
    const auto mask = masks ? (*masks)(*image) : nullptr;
    auto& extractor = *matched->extractors[extracted++ % matched->extractors.size()];
    pending.push_back({index, std::async(std::launch::async, [&extractor, image, mask] {
                         return source_features(extractor.extract(matcher_frame(*image), kCameraMatchKeypoints), *image, mask.get());
                       })});
  };
  // A matched frame's keypoints go to the matcher, and the strongest seed the point tracker.
  const auto take_keypoints = [&](std::size_t index) {
    const auto began = Clock::now();
    auto set = pending.front().features.get();
    timing.detect += since(began);  // only the wait: extraction itself runs beside tracking
    pending.pop_front();
    dump_camera_keypoints(matched->positions.size(), set->positions);
    matched->decoded.push_back(index);
    matched->positions.push_back(set->positions);
    matched->continued.emplace_back();
    std::vector<std::uint32_t> order;
    for (std::uint32_t i = 0; i < set->size(); ++i)
      if (!set->ignored[i]) order.push_back(i);
    std::ranges::stable_sort(order, std::greater{}, [&](std::uint32_t i) { return set->scores[i]; });
    order.resize(std::min(order.size(), target));
    live.clear();
    for (const auto k : order) live.push_back({k, {set->positions[2 * k], set->positions[2 * k + 1]}, {}});
    matched->matching->add(std::move(set));
  };
  const auto process_held = [&] {
    auto [index, image] = std::move(held.front());
    held.pop_front();
    if (index % matched->step == 0) {
      take_keypoints(index);
    } else if (!live.empty() && tracked) {
      std::vector<AnalysisPoint> points;
      points.reserve(live.size());
      for (const auto& l : live) points.push_back({l.position, pattern_box, search_box, l.reference});
      const auto began = Clock::now();
      const auto matches = analyzer->track(*tracked, *image, points, stop);
      timing.track += since(began);
      // Seeds of the current matched frame: their samples join that keypoint's track.
      auto& continued = matched->continued.back();
      std::vector<Live> kept;
      for (std::size_t i = 0; i < live.size() && i < matches.size(); ++i) {
        const auto& m = matches[i];
        if (!m.valid) continue;
        continued[live[i].track].push_back({*image->source_frame, m.position, m.quality, m.error, true, false, false});
        kept.push_back({live[i].track, m.position, m.reference});
      }
      timing.features += kept.size();
      live = std::move(kept);
    }
    ++frames;
    if (publish) publish({frames, std::max(total, frames), live.size(), matched->positions.size(), image,
                          timeline_frame(*image->source_frame), {}});
    tracked = std::move(image);
  };
  const auto hold = [&](std::shared_ptr<const ImagePixels> image) {
    decoded.push_back(*image->source_frame);
    const auto index = decoded.size() - 1;
    if (index % matched->step == 0) {
      while (pending.size() >= matched->extractors.size() && !stop.stop_requested()) process_held();
      submit(image, index);
    }
    held.emplace_back(index, std::move(image));
  };
  auto previous = open(display.front().first);
  const double duration = std::max(1e-6, previous->source_frame->end_seconds() - previous->source_frame->seconds());
  total = std::size_t(std::lround((display.back().first - previous->source_frame->seconds()) / duration)) + 1;
  if (matched) {
    matched->step = camera_match_step(duration);
    hold(previous);
  } else {
    decoded.push_back(*previous->source_frame);
    spawn(*previous, true);
    ++frames;
    if (publish) publish({frames, total, live.size(), observations.size(), previous, timeline_frame(*previous->source_frame), {}});
  }
  while (!stop.stop_requested()) {
    const auto& frame = *previous->source_frame;
    // PTS rounding (coarse container time bases) still belongs to the range's last shown frame.
    const auto rounding = std::min(.5 * double(frame.time_base_num) / frame.time_base_den,
                                   .125 * (frame.end_seconds() - frame.seconds())) + kDisplayTolerance;
    if (frame.end_seconds() > display.back().first + rounding) break;
    auto next = open(frame.end_seconds());
    if (next->source_frame->pts == frame.pts || next->source_frame->seconds() > display.back().first + rounding) break;
    if (matched) {
      hold(next);
      previous = std::move(next);
      continue;
    }
    if (!live.empty()) {
      std::vector<AnalysisPoint> points;
      points.reserve(live.size());
      for (const auto& l : live) points.push_back({l.position, pattern_box, search_box, l.reference});
      const auto began = Clock::now();
      const auto matches = analyzer->track(*previous, *next, points, stop);
      timing.track += since(began);
      if (stop.stop_requested()) break;
      std::vector<Live> kept;
      kept.reserve(live.size());
      for (std::size_t i = 0; i < live.size(); ++i) {
        const auto& m = matches[i];
        if (!m.valid) continue; // an automatic feature ends at its first loss
        observations[live[i].track].push_back({*next->source_frame, m.position, m.quality, m.error, true, false, false});
        kept.push_back({live[i].track, m.position, m.reference});
      }
      timing.features += kept.size();
      // Features that converged onto one another: the older one stays.
      std::ranges::sort(kept, {}, &Live::track);
      std::unordered_map<std::int64_t, std::vector<std::size_t>> grid;
      const double cell = std::max(1., detect.spacing / 2);
      const auto key = [&](double x, double y) { return (std::int64_t(std::floor(x / cell)) << 32) ^ std::int64_t(std::floor(y / cell)); };
      std::vector<Live> distinct;
      distinct.reserve(kept.size());
      for (const auto& l : kept) {
        bool close = false;
        const auto cx = std::floor(l.position.x / cell), cy = std::floor(l.position.y / cell);
        for (int dx = -1; dx <= 1 && !close; ++dx)
          for (int dy = -1; dy <= 1 && !close; ++dy)
            if (const auto at = grid.find(key((cx + dx) * cell, (cy + dy) * cell)); at != grid.end())
              for (const auto j : at->second)
                if (std::hypot(distinct[j].position.x - l.position.x, distinct[j].position.y - l.position.y) < cell) { close = true; break; }
        if (close) { observations[l.track].pop_back(); continue; } // its last sample duplicates an older feature
        grid[key(l.position.x, l.position.y)].push_back(distinct.size());
        distinct.push_back(l);
      }
      live = std::move(distinct);
    }
    decoded.push_back(*next->source_frame);
    ++frames;
    spawn(*next, frames % 10 == 0);
    if (publish) publish({frames, std::max(total, frames), live.size(), observations.size(), next, timeline_frame(*next->source_frame), {}});
    previous = std::move(next);
  }
  if (matched) {
    while (!held.empty() && !stop.stop_requested()) process_held();
    // Extractions still running end with their processes.
    if (stop.stop_requested()) {
      for (auto& extractor : matched->extractors) extractor->cancel();
      for (auto& waiting : pending) {
        try {
          (void)waiting.features.get();
        } catch (const std::exception&) {
        }
      }
      pending.clear();
    }
  }
  timing.frames = frames;
  run.first_pts = decoded.front().pts; run.last_pts = decoded.back().pts;
  run.frames = merge_tracking_frames(request.intent.frames, decoded.front(), decoded);
  std::size_t min_lifetime = kCameraTrackMinLifetime;
  if (matched) {
    // Each joined track: its keypoint on every matched frame, each followed by the point tracker's
    // samples of that keypoint up to the next matched frame (when it was a seed).
    // Twice the Features setting per matched frame: long tracks, and a solve of bounded size.
    const auto tracks = budget_feature_tracks(matched->matching->finish(stop, [&](const CameraFeatureMatching::Progress& p) {
      if (publish) publish({frames, std::max(total, frames), live.size(), matched->positions.size(), tracked, std::nullopt,
                            "Matching features " + std::to_string(p.frames_done) + "/" + std::to_string(p.frames) + " frames"});
    }), matched->positions.size(), 2 * target, [&](const FeatureTrack& track) {
      return std::ranges::any_of(track, [&](const auto& entry) { return matched->continued[entry[0]].contains(entry[1]); });
    });
    timing.match = matched->matching->seconds();
    observations.clear();
    observations.reserve(tracks.size());
    for (const auto& track : tracks) {
      auto& list = observations.emplace_back();
      for (const auto& [frame, keypoint] : track) {
        const auto& positions = matched->positions[frame];
        const Point position{positions[2 * keypoint], positions[2 * keypoint + 1]};
        list.push_back({decoded[matched->decoded[frame]], position, 1.f, 0.f, true, false, false});
        const auto& continued = matched->continued[frame];
        if (const auto at = continued.find(keypoint); at != continued.end()) list.insert(list.end(), at->second.begin(), at->second.end());
      }
    }
    min_lifetime = kCameraMatchMinFrames;
  }
  std::size_t number{};
  for (auto& list : observations) {
    if (list.size() < min_lifetime) continue;
    PointTrackIntent point;
    point.id = make_uuid_v7();
    point.name = "Auto " + std::to_string(++number);
    point.automatic = true;
    point.seed_frame = list.front().frame; point.seed = list.front().position;
    point.anchors = {{point.seed_frame, point.seed, 1}};
    point.pattern = pattern_box; point.search = search_box;
    point.provenance = {{list.front().frame.pts, list.back().frame.end_pts, pattern_box, search_box, list.front().frame.pts, false, 1, 0, 0, 0, 0,
                         request.inputs.masks, request.inputs.lens}};
    point.samples = finish_tracking_samples(pack_tracking_samples(*run.frames, list));
    run.tracks.push_back(std::move(point));
    list = {};
  }
  return run;
}
} // namespace vecto::core
