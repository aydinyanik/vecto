#include "opencv_analyzer.hpp"
#include "ceres_camera_solver.hpp"
#include "opencv_features.hpp"
#include "opencv_patch.hpp"
#include "opencv_lens.hpp"
#include "opencv_masked.hpp"
#include "opencv_planar.hpp"
#include "opencv_reacquire.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/core/playback_cache.hpp"
#include <opencv2/calib3d.hpp>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
// Loss gates and refinement limits, calibrated on real footage (Big Buck Bunny
// 1080p30 WebM/AV1, CityHall 1080p60 WebM/AV1, Sintel 1080p AV1): occlusions by
// passing cars and features leaving the frame stop; ordinary handheld/dolly
// shots, foliage and lighting drift continue. Recorded in provenance().
constexpr double kMinDeviation = 2;      // pattern standard deviation, 8-bit sqrt luma
constexpr double kFrameCorrelation = .8; // ZNCC previous pattern -> matched pattern
constexpr double kLossCorrelation = .75; // ZNCC reference -> refined pattern
constexpr double kRekeyCorrelation = .9; // below this the reference is refreshed
constexpr double kWeakTexture = 2;       // RMS gradient along the weakest axis, levels/px
constexpr int kLevels = 3;               // pyramid levels above the source

// The depth cv::buildOpticalFlowPyramid builds for this window (it stops halving once a
// level would be no larger than the window).
int pyramid_levels(cv::Size size, cv::Size window) {
  for (int level = 0; level < kLevels; ++level) {
    size = cv::Size((size.width + 1) / 2, (size.height + 1) / 2);
    if (size.width <= window.width || size.height <= window.height) return level;
  }
  return kLevels;
}
double fb_limit(cv::Size half) { return std::max(1., .08 * box_scale(half)); }

// Weakest-axis RMS gradient of a pattern (structure tensor minimum eigenvalue).
double texture(const cv::Mat& luma, cv::Point2d center, int radius) {
  const auto p = sample(luma, {radius + 1, radius + 1}, center);
  const cv::Rect inner(1, 1, 2 * radius + 1, 2 * radius + 1);
  cv::Mat gx = (p(inner + cv::Point(1, 0)) - p(inner - cv::Point(1, 0))) * .5;
  cv::Mat gy = (p(inner + cv::Point(0, 1)) - p(inner - cv::Point(0, 1))) * .5;
  const double n = double(inner.area()), a = gx.dot(gx) / n, b = gx.dot(gy) / n, c = gy.dot(gy) / n;
  return std::sqrt(std::max(0., .5 * (a + c - std::sqrt((a - c) * (a - c) + 4 * b * b))));
}

class Analyzer final : public core::MotionAnalyzer {
 public:
  void set_extra_lanes(unsigned lanes) override { extra_lanes_ = lanes; }
  void set_masks(core::AnalysisMaskSource source) override { masks_ = std::move(source); }
  void set_lens(const core::TrackingLens& lens) override { lens_.set(lens); }
  PreparationCounts preparation_counts() const override { return counts_; }
  std::string provenance() const override {
    return "OpenCV 4.12.0; linear-luma sqrt 8-bit; LK 4 levels/30 iterations/.01px frame-to-frame; "
           "inverse-compositional ZNCC refinement to reference (<=max(2px,.25r)); reference refresh ZNCC<.9; "
           "loss: FB>max(1px,.08r), frame ZNCC<.8, reference ZNCC<.75, deviation<2, pattern outside frame, motion>search; "
           "auto pattern r=clamp(.0095*sqrt(WH),6,64), x1.4 up to 2.5x while weakest-axis gradient<2/px; search=max(3r,.05*sqrt(WH)); "
           "w x h boxes: r=sqrt(rx*ry) in limits; " + reacquire_provenance() + "; " + planar_provenance();
  }
  // Surfaces: corners cross the lens boundary; frames and masks are the analysis domain's.
  std::shared_ptr<const core::AnalysisSurfaceState> surface_key(const core::ImagePixels& key, const core::AnalysisSurfaceKey& request) override {
    const auto frame = analysed(key);
    auto ideal = request;
    const auto corners = lens_.to_canvas(request.corners);
    if (!corners) return {};
    ideal.corners = *corners;
    return planar_key(*frame.image, ideal, frame.mask.get());
  }
  std::shared_ptr<const core::AnalysisSurfaceState> surface_resume(const std::shared_ptr<const core::AnalysisSurfaceState>& key,
      const core::SurfaceQuad& corners, const core::ImagePixels& start) override {
    const auto frame = analysed(start);
    const auto ideal = lens_.to_canvas(corners);
    return ideal ? planar_resume(key, *ideal, *frame.image, frame.mask.get()) : nullptr;
  }
  std::shared_ptr<const core::AnalysisSurfaceState> surface_hold(const std::shared_ptr<const core::AnalysisSurfaceState>& state,
      const core::ImagePixels& last) override {
    return planar_hold(state, *analysed(last).image);
  }
  std::vector<core::AnalysisSurfaceMatch> track_surfaces(const core::ImagePixels& previous, const core::ImagePixels& next,
      std::span<const core::AnalysisSurfaceStep> steps, std::stop_token stop) override {
    const auto a = analysed(previous), b = analysed(next);
    std::vector<core::AnalysisSurfaceMatch> output(steps.size());
    run_lanes(steps.size(), [&](std::size_t i) {
      if (!stop.stop_requested()) output[i] = planar_step(*a.image, *b.image, steps[i], a.mask.get(), b.mask.get());
    });
    if (lens_.active()) for (auto& match : output) match.corners = lens_.to_raw(match.corners);
    return output;
  }
  core::AnalysisRegion suggest_region(const core::ImagePixels& image, core::Point position) const override {
    auto region = MotionAnalyzer::suggest_region(image, position);
    if ((image.half_rgba.size() != std::size_t(image.width) * image.height && !core::analysis_luma(image)) || !image.width || !image.height) return region;
    const double edge = std::floor(std::min({position.x, position.y, image.width - position.x, image.height - position.y})) - 1;
    const double largest = std::min(2.5 * region.pattern.x, std::min(edge, 128.));
    // Convert only the neighbourhood the largest candidate pattern can read.
    const int reach = static_cast<int>(std::ceil(largest)) + 3;
    const cv::Rect roi = cv::Rect(static_cast<int>(position.x) - reach, static_cast<int>(position.y) - reach, 2 * reach + 1, 2 * reach + 1) &
        cv::Rect(0, 0, static_cast<int>(image.width), static_cast<int>(image.height));
    if (roi.area() <= 0) return region;
    const auto luma = channel(image, roi);
    const cv::Point2d local(position.x - roi.x, position.y - roi.y);
    auto radius = region.pattern.x;
    while (texture(luma, local, static_cast<int>(radius)) < kWeakTexture) {
      if (radius >= largest) { region.weak_texture = true; break; }
      radius = std::min(largest, std::round(radius * 1.4));
    }
    const auto search = std::clamp(std::max(region.search.x, 3 * radius), radius, 2048.);
    region.pattern = {radius, radius}; region.search = {search, search};
    return region;
  }
  std::vector<core::Point> detect_features(const core::ImagePixels& image, const core::AnalysisFeatureRequest& request) override {
    const auto luma = core::analysis_luma(image);
    if ((!luma && image.half_rgba.size() != std::size_t(image.width) * image.height) || !image.width || !image.height) return {};
    // The gray this analyzer already prepared for the frame (tracking reached it first), else its own.
    cv::Mat gray;
    const auto domain = core::tracking_image_domain(image);
    for (const auto& cached : frames_)
      if (cached && image.source_frame && cached->frame == image.source_frame && cached->domain == domain) { gray = cached->gray; break; }
    if (gray.empty())
      gray = luma ? cv::Mat(int(image.height), int(image.width), CV_8U, const_cast<std::uint8_t*>(luma->bytes.data())) : channel(image);
    const auto mask = masks_ ? masks_(image) : nullptr;
    // The texture floor's reference: the run's first frame's strongest corner (one full-frame pass).
    if (!(feature_strength_ > 0)) feature_strength_ = corner_strength(gray);
    return detect_corner_features(gray, mask.get(), request, feature_strength_);
  }
  std::vector<bool> epipolar_inliers(std::span<const core::Point> a, std::span<const core::Point> b,
                                     double threshold) const override {
    std::vector<bool> inliers(a.size(), false);
    if (a.size() != b.size() || a.size() < 8) return inliers;
    std::vector<cv::Point2f> first, second;
    std::vector<std::size_t> index;
    for (std::size_t i = 0; i < a.size(); ++i) {
      const auto pa = lens_.to_canvas(a[i]), pb = lens_.to_canvas(b[i]);
      if (!pa || !pb) continue;
      first.emplace_back(float(pa->x), float(pa->y));
      second.emplace_back(float(pb->x), float(pb->y));
      index.push_back(i);
    }
    if (first.size() < 8) return inliers;
    cv::Mat mask;
    const auto fundamental = cv::findFundamentalMat(first, second, cv::USAC_MAGSAC, threshold, .999, 10000, mask);
    if (fundamental.empty() || mask.empty()) return inliers;
    for (std::size_t i = 0; i < index.size(); ++i) inliers[index[i]] = mask.at<std::uint8_t>(int(i)) != 0;
    return inliers;
  }
  std::vector<core::AnalysisMatch> track(const core::ImagePixels& first, const core::ImagePixels& second,
      std::span<const core::AnalysisPoint> points, std::stop_token stop) override {
    return track_and_reacquire(first, second, points, {}, stop).tracked;
  }
  // Points: positions cross the lens boundary (raw <-> analysis canvas), frames and masks are the
  // analysis domain's. Without a lens or masks the frames pass through unchanged.
  TrackAndReacquire track_and_reacquire(const core::ImagePixels& first, const core::ImagePixels& second,
      std::span<const core::AnalysisPoint> points, std::span<const core::AnalysisReacquire> requests, std::stop_token stop) override {
    const auto a = analysed(first), b = analysed(second);
    if (!lens_.active()) return track_frames(first, second, points, requests, stop, a.mask.get(), b.mask.get(), nullptr);
    // Pattern and search extents follow the undistortion's local magnification (review M3): a box
    // keeps the scene detail its raw extents cover, and a raw motion its raw reach.
    std::vector<core::AnalysisPoint> ideal(points.begin(), points.end());
    for (auto& point : ideal) {
      point.pattern = lens_.to_canvas(point.position, point.pattern);
      point.search = lens_.to_canvas(point.position, point.search);
      point.position = canvas_point(point.position);
    }
    std::vector<core::AnalysisReacquire> relocalise(requests.begin(), requests.end());
    for (auto& request : relocalise) relocalise_in_canvas(request);
    auto result = track_frames(*a.image, *b.image, ideal, relocalise, stop, a.mask.get(), b.mask.get(), lens_.outside());
    for (auto& match : result.tracked) match.position = lens_.to_raw(match.position);
    for (auto& match : result.reacquired) match.position = lens_.to_raw(match.position);
    return result;
  }
 private:
  struct Analysed final {
    std::shared_ptr<const core::ImagePixels> image;
    std::shared_ptr<const core::AnalysisMask> mask;
  };
  // The frame the analysis reads (lens domain) and its mask there.
  Analysed analysed(const core::ImagePixels& raw) {
    auto mask = masks_ ? masks_(raw) : nullptr;
    return {lens_.image(raw), lens_.mask(raw, std::move(mask))};
  }
  core::Point canvas_point(core::Point raw) const {
    const auto mapped = lens_.to_canvas(raw);
    return mapped ? *mapped : core::Point{-1e9, -1e9}; // outside the lens: the edge rule loses it
  }
  void relocalise_in_canvas(core::AnalysisReacquire& request) const {
    const auto raw = request.predicted;
    request.search = lens_.to_canvas(raw, request.search);
    request.reach = lens_.to_canvas(raw, {request.reach, request.reach}).x;
    request.predicted = canvas_point(raw);
  }
  TrackAndReacquire track_frames(const core::ImagePixels& first, const core::ImagePixels& second,
      std::span<const core::AnalysisPoint> points, std::span<const core::AnalysisReacquire> requests, std::stop_token stop,
      const core::AnalysisMask* mask_a, const core::AnalysisMask* mask_b, const core::PixelCoverage* outside) {
    if (first.width != second.width || first.height != second.height) throw std::runtime_error("Tracking source dimensions changed");
    // Each point's pattern half: its own, or its reference's while that is within a pixel (or 6 %)
    // per axis (a lens-scaled pattern changes slowly; a rebuilt reference would drift). Without a
    // lens a pattern never changes, so this is the point's own half.
    std::vector<cv::Size> radii(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
      radii[i] = pattern_half(points[i].pattern);
      const auto* reference = dynamic_cast<const Reference*>(points[i].reference.get());
      const auto close = [](int a, int b) { return std::abs(a - b) <= std::max(1, int(std::lround(.06 * b))); };
      if (reference && close(reference->half.width, radii[i].width) && close(reference->half.height, radii[i].height)) radii[i] = reference->half;
    }
    // The pyramid depth buildOpticalFlowPyramid gives a point's own LK window depends on
    // that window. Points are grouped by depth and each group shares one pyramid padded for
    // its largest window: padding never changes LK results, so a track gives bit-identical
    // results alone or in any batch.
    const cv::Size image(static_cast<int>(first.width), static_cast<int>(first.height));
    // A w x h window joins a group of its depth only while the group's padded window (the
    // largest width and height) still gives that depth, so every member keeps its own depth.
    std::vector<cv::Size> windows;
    std::vector<std::size_t> group_of(points.size());
    std::vector<int> group_levels;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto half = radii[i];
      const cv::Size window(2 * half.width + 1, 2 * half.height + 1);
      const auto levels = pyramid_levels(image, window);
      std::size_t g = 0;
      for (; g < group_levels.size(); ++g) {
        const cv::Size padded(std::max(windows[g].width, window.width), std::max(windows[g].height, window.height));
        if (group_levels[g] == levels && pyramid_levels(image, padded) == levels) { windows[g] = padded; break; }
      }
      if (g == group_levels.size()) { group_levels.push_back(levels); windows.push_back(window); }
      group_of[i] = g;
    }
    // Keep only prepared frames of this pair; drop the older frame before admitting the next.
    std::erase_if(frames_, [&](const auto& cached) {
      return !cached->frame || (cached->frame != first.source_frame && cached->frame != second.source_frame);
    });
    std::vector<std::shared_ptr<Prepared>> prepared_a, prepared_b;
    for (const auto& window : windows) { prepared_a.push_back(prepare(first, window)); prepared_b.push_back(prepare(second, window)); }
    TrackAndReacquire results;
    auto& output = results.tracked; output.resize(points.size());
    const auto match = [&](std::size_t i) {
      if (stop.stop_requested()) return;
      const auto& p = points[i];
      const auto& a = prepared_a[group_of[i]]->gray; const auto& b = prepared_b[group_of[i]]->gray;
      const auto& ap = prepared_a[group_of[i]]->pyramid; const auto& bp = prepared_b[group_of[i]]->pyramid;
      const auto levels = std::min(prepared_a[group_of[i]]->levels, prepared_b[group_of[i]]->levels);
      auto& result = output[i]; result.position = p.position;
      const auto radius = radii[i];
      const cv::Size support(2 * radius.width + 1, 2 * radius.height + 1);
      const cv::Point2d start(p.position.x, p.position.y);
      const auto lose = [&](core::AnalysisLoss loss) { result.valid = false; result.quality = 0; result.loss = loss; };
      // The frame edge: the pattern lies inside the image and (with a lens) reads no canvas pixel
      // outside the raw frame (review M2: replicated border smear is never matched).
      const auto fits = [&](const cv::Mat& image, cv::Point2d at) { return inside(image, at, radius) && !reads_outside(outside, at, radius); };
      if (!fits(a, start)) return lose(core::AnalysisLoss::edge);
      const auto patch = sample(a, radius, start);
      cv::Scalar mean, deviation; cv::meanStdDev(patch, mean, deviation);
      if (deviation[0] < kMinDeviation) return lose(core::AnalysisLoss::texture);
      auto reference = std::dynamic_pointer_cast<const Reference>(p.reference);
      if (!reference || reference->half != radius) reference = std::make_shared<const Reference>(a, start, radius, mask_a);
      // Analysis masks within reach on either frame: the masked match (masked pixels never vote).
      const cv::Size reach(radius.width + int(std::ceil(p.search.x)), radius.height + int(std::ceil(p.search.y)));
      const bool masked = mask_near(mask_a, start, reach) || mask_near(mask_b, start, reach);
      if (masked) {
        std::optional<cv::Point2d> predicted;
        const std::vector<cv::Point2f> from{cv::Point2f(float(start.x - .5), float(start.y - .5))};
        std::vector<cv::Point2f> to; std::vector<unsigned char> found; std::vector<float> residuals;
        cv::calcOpticalFlowPyrLK(ap, bp, from, to, found, residuals, support, levels,
            cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 30, .01));
        if (found[0] && std::isfinite(to[0].x) && std::isfinite(to[0].y)) predicted = cv::Point2d(to[0].x + .5, to[0].y + .5);
        result = masked_point_match(a, b, mask_a, mask_b, outside, reference, start, predicted, p.search,
            {kFrameCorrelation, kLossCorrelation, kRekeyCorrelation, fb_limit(radius)});
        return;
      }
      // Clear of the masks again: a reference built while partly masked holds occluder pixels where
      // its weights are 0, so the unmasked fit starts from a clean one of the last (correct) position.
      if (!reference->weights.empty()) reference = std::make_shared<const Reference>(a, start, radius);
      // Frame-to-frame pyramidal LK predicts large motion; forward-backward checks it.
      const std::vector<cv::Point2f> input{cv::Point2f(float(start.x - .5), float(start.y - .5))};
      std::vector<cv::Point2f> next, back; std::vector<unsigned char> ok, backward; std::vector<float> errors, reverse_errors;
      const auto criteria = cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 30, .01);
      cv::calcOpticalFlowPyrLK(ap, bp, input, next, ok, errors, support, levels, criteria);
      if (!ok[0] || !std::isfinite(next[0].x) || !std::isfinite(next[0].y) ||
          std::abs(next[0].x - input[0].x) > p.search.x || std::abs(next[0].y - input[0].y) > p.search.y) return lose(core::AnalysisLoss::motion);
      cv::Point2d moved(next[0].x + .5, next[0].y + .5);
      result.position = {moved.x, moved.y};
      if (!fits(b, moved)) return lose(core::AnalysisLoss::edge);
      cv::calcOpticalFlowPyrLK(bp, ap, next, back, backward, reverse_errors, support, levels, criteria);
      const auto consistency = backward[0] ? cv::norm(back[0] - input[0]) : std::numeric_limits<double>::infinity();
      const auto frame_correlation = correlation(patch, sample(b, radius, moved));
      // Drift correction: refine against the reference appearance, not only the
      // previous frame, so per-frame LK error does not accumulate.
      auto refined = moved;
      const auto reference_correlation = reference->refine(b, refined);
      auto similarity = correlation(sample(b, radius, moved), reference->normalized);
      if (std::isfinite(reference_correlation) && reference_correlation >= similarity && fits(b, refined) &&
          std::hypot(refined.x - moved.x, refined.y - moved.y) <= correction_limit(radius)) {
        moved = refined; similarity = reference_correlation;
      }
      result.position = {moved.x, moved.y};
      result.error = static_cast<float>(consistency);
      if (!(consistency <= fb_limit(radius))) return lose(core::AnalysisLoss::unreliable);
      if (!(frame_correlation >= kFrameCorrelation) || !(similarity >= kLossCorrelation)) return lose(core::AnalysisLoss::changed);
      result.valid = true; result.loss = core::AnalysisLoss::none;
      result.quality = static_cast<float>(std::clamp(similarity, 0., 1.));
      // Refresh the reference only when the appearance has drifted from it, so
      // drift can enter at refresh events, never on every frame.
      result.reference = similarity < kRekeyCorrelation ? std::make_shared<const Reference>(b, moved, radius) : std::move(reference);
    };
    // One parallel batch: the frame tiles the relocalisation requests need (longest items
    // first), then every point; the requests' matching follows once their tiles exist.
    auto tiles = requests.empty() ? nullptr : std::make_shared<FrameTiles>(second);
    const auto needed = tiles ? missing_tiles(*tiles, requests) : std::vector<int>{};
    const auto count = needed.size() + points.size();
    const auto item = [&](std::size_t i) { if (i < needed.size()) { if (!stop.stop_requested()) tiles->detect(needed[i]); } else match(i - needed.size()); };
    if (!extra_lanes_ || count < 2) { for (std::size_t i = 0; i < count; ++i) item(i); }
    else core::parallel_work(count, count * 65536, item, core::WorkOrder::dynamic);
    if (tiles) { results.reacquired = match_requests(*tiles, requests, stop); results.features = std::move(tiles); }
    refuse_unusable(results.reacquired, requests, mask_b, outside);
    return results;
  }
  // A relocalised pattern (the request's own pattern half) is refused where it reads canvas pixels
  // outside the raw frame (lost at the edge) or is mostly masked (the match waits until it is clear).
  static void refuse_unusable(std::vector<core::AnalysisMatch>& matches, std::span<const core::AnalysisReacquire> requests,
      const core::AnalysisMask* mask, const core::PixelCoverage* outside) {
    if (!outside && (!mask || mask->usable.empty())) return;
    for (std::size_t i = 0; i < matches.size() && i < requests.size(); ++i) {
      auto& match = matches[i];
      if (!match.valid) continue;
      const cv::Point2d at(match.position.x, match.position.y);
      const auto half = requests[i].keyframe ? keyframe_half(*requests[i].keyframe) : cv::Size(4, 4);
      const auto loss = reads_outside(outside, at, half) ? core::AnalysisLoss::edge
          : usable_share(mask, at, half) < kMaskedSupport ? core::AnalysisLoss::masked : core::AnalysisLoss::none;
      if (loss != core::AnalysisLoss::none) { match.valid = false; match.quality = 0; match.loss = loss; }
    }
  }
 public:
  std::vector<core::AnalysisKeyframeResult> keyframes(const core::ImagePixels& raw, std::span<const core::AnalysisPoint> raw_points) override {
    const auto frame = analysed(raw);
    const auto& image = *frame.image;
    std::vector<core::AnalysisPoint> points(raw_points.begin(), raw_points.end());
    if (lens_.active())
      for (auto& point : points) { point.pattern = lens_.to_canvas(point.position, point.pattern); point.position = canvas_point(point.position); }
    const auto* outside = lens_.outside();
    std::vector<std::shared_ptr<core::AnalysisKeyframe>> built(points.size());
    run_lanes(points.size(), [&](std::size_t i) {
      // A pattern reading smeared border pixels describes no feature of the footage.
      if (reads_outside(outside, {points[i].position.x, points[i].position.y}, pattern_half(points[i].pattern))) return;
      built[i] = build_keyframe(image, points[i].position, points[i].pattern);
    });
    // Budget admission in request (lane) order, after the parallel build: which tracks get a
    // keyframe never depends on thread timing; a refusal is reported as such.
    std::vector<core::AnalysisKeyframeResult> output(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
      if (!built[i]) continue;
      if (admit_keyframe(*built[i])) output[i].keyframe = std::move(built[i]); else output[i].budget = true;
    }
    return output;
  }
  std::vector<core::AnalysisMatch> reacquire(const core::ImagePixels& raw, std::span<const core::AnalysisReacquire> raw_requests,
      std::stop_token stop, std::shared_ptr<core::AnalysisFrameFeatures>* features) override {
    const auto frame = analysed(raw);
    const auto& image = *frame.image;
    std::vector<core::AnalysisReacquire> requests(raw_requests.begin(), raw_requests.end());
    if (lens_.active()) for (auto& request : requests) relocalise_in_canvas(request);
    // Detect the tiles the requests cover that this frame has not detected yet, then match.
    auto tiles = features ? std::dynamic_pointer_cast<FrameTiles>(*features) : nullptr;
    if (!tiles || !tiles->rebind(image)) tiles = std::make_shared<FrameTiles>(image);
    const auto needed = missing_tiles(*tiles, requests);
    run_lanes(needed.size(), [&](std::size_t k) { if (!stop.stop_requested()) tiles->detect(needed[k]); });
    auto output = match_requests(*tiles, requests, stop);
    refuse_unusable(output, requests, frame.mask.get(), lens_.outside());
    if (lens_.active()) for (auto& match : output) match.position = lens_.to_raw(match.position);
    if (features) *features = std::move(tiles);
    return output;
  }
 private:
  // The tiles of `tiles`' frame the requests cover that are not detected yet (ascending).
  static std::vector<int> missing_tiles(const FrameTiles& tiles, std::span<const core::AnalysisReacquire> requests) {
    std::vector<int> needed;
    for (const auto& request : requests)
      for (const auto tile : tiles.cover(request)) if (!tiles.tile(tile).detected) needed.push_back(tile);
    std::ranges::sort(needed); needed.erase(std::unique(needed.begin(), needed.end()), needed.end());
    return needed;
  }
  std::vector<core::AnalysisMatch> match_requests(const FrameTiles& tiles, std::span<const core::AnalysisReacquire> requests, std::stop_token stop) {
    std::vector<core::AnalysisMatch> output(requests.size());
    for (std::size_t i = 0; i < requests.size(); ++i) output[i].position = requests[i].predicted;
    run_lanes(requests.size(), [&](std::size_t i) { if (!stop.stop_requested()) output[i] = reacquire_feature(tiles, requests[i]); });
    return output;
  }
  // Items on this lane, plus the shared pool's admitted lanes when the job grants them.
  template <class Work> void run_lanes(std::size_t count, Work&& work) {
    if (!extra_lanes_ || count < 2) { for (std::size_t i = 0; i < count; ++i) work(i); return; }
    const auto lanes = std::min(count, std::size_t(extra_lanes_) + 1);
    core::parallel_work(lanes, count * 65536, [&](std::size_t lane) { for (auto i = lane; i < count; i += lanes) work(i); });
  }
  struct Prepared {
    std::optional<core::SourceFrameId> frame;
    core::SourceImageDomain domain;
    cv::Size window;
    std::shared_ptr<void> accounting;
    std::shared_ptr<const core::AnalysisLuma> luma; // owns `gray` when the frame carries it
    cv::Mat gray;
    std::vector<cv::Mat> pyramid;
    int levels{};
  };
  std::shared_ptr<Prepared> prepare(const core::ImagePixels& image, cv::Size window) {
    const auto domain = core::tracking_image_domain(image);
    std::shared_ptr<Prepared> same_frame;
    for (const auto& cached : frames_)
      if (cached && image.source_frame && cached->frame == image.source_frame && cached->domain == domain) {
        if (cached->window == window) return cached;
        same_frame = cached;
      }
    auto prepared = std::make_shared<Prepared>();
    auto& cache = core::PlaybackCache::instance();
    const auto n = std::uint64_t(image.width) * image.height;
    // Carried luma is shared, not converted; otherwise RGBA32F + alpha32F + luma32F.
    auto luma = same_frame ? same_frame->luma : core::analysis_luma(image);
    const bool convert = !luma && !same_frame;
    auto workspace = convert ? cache.reserve(n * 24) : std::shared_ptr<void>();
    if (convert && !workspace) throw std::runtime_error("Tracking conversion memory budget exhausted");
    // Gray + pyramid intensities/derivatives, with border padding at every level.
    std::uint64_t bytes = convert ? n : 0;
    auto width = image.width, height = image.height;
    for (int level = 0; level <= kLevels; ++level) {
      bytes += (std::uint64_t(width) + 2 * window.width) * (std::uint64_t(height) + 2 * window.height) * 5;
      width = (width + 1) / 2; height = (height + 1) / 2;
    }
    prepared->accounting = cache.reserve(bytes);
    if (!prepared->accounting) throw std::runtime_error("Tracking pyramid memory budget exhausted");
    prepared->frame = image.source_frame; prepared->domain = domain; prepared->window = window;
    if (same_frame) { prepared->luma = same_frame->luma; prepared->gray = same_frame->gray; }
    else if (luma) {
      prepared->luma = std::move(luma);
      prepared->gray = cv::Mat(static_cast<int>(image.height), static_cast<int>(image.width), CV_8U, const_cast<std::uint8_t*>(prepared->luma->bytes.data()));
    } else {
      // Frames without carried luma (external decoder runtimes) convert their half floats in row bands
      // on the admitted lanes: per-pixel work, so the result equals one pass.
      cv::Mat gray(static_cast<int>(image.height), static_cast<int>(image.width), CV_8U);
      const auto bands = std::size_t(std::min(16u, extra_lanes_ + 1));
      run_lanes(bands, [&](std::size_t band) {
        const int r0 = int(std::size_t(gray.rows) * band / bands), r1 = int(std::size_t(gray.rows) * (band + 1) / bands);
        if (r1 > r0) channel(image, cv::Rect(0, r0, gray.cols, r1 - r0)).copyTo(gray.rowRange(r0, r1));
      });
      prepared->gray = gray;
    }
    if (!same_frame) ++counts_.grayscale;
    prepared->levels = cv::buildOpticalFlowPyramid(prepared->gray, prepared->pyramid, window, kLevels); ++counts_.pyramids;
    frames_.push_back(prepared);
    return prepared;
  }
  unsigned extra_lanes_{};
  double feature_strength_{};     // automatic features' texture reference (first detected frame)
  core::AnalysisMaskSource masks_; // the run's analysis masks (empty: none)
  LensDomain lens_;                 // the run's known lens (inactive: identity)
  PreparationCounts counts_;
  std::vector<std::shared_ptr<Prepared>> frames_; // prepared frames of the current pair
};
} // namespace
void install_opencv_analyzer() {
  static std::once_flag once;
  std::call_once(once, [] { cv::setNumThreads(1); });
  core::install_motion_analyzer([] { return std::make_unique<Analyzer>(); });
#ifdef VECTO_CAMERA_SOLVER
  install_ceres_camera_solver();  // Camera Track's solver (TRACK-003), when the Ceres SDK was provisioned
  install_lens_calibrator_adapter(); // target lens calibration (TRACK-004 T4b)
#endif
}
} // namespace vecto::motion_analysis
