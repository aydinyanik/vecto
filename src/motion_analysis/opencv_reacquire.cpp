#include "vecto/platform/environment.hpp"
#include "opencv_reacquire.hpp"
#include "opencv_patch.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include <opencv2/calib3d.hpp>
#include <opencv2/features2d.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
// Verification gates (recorded in reacquire_provenance()). A match must survive every one:
// when in doubt the track stays lost rather than joining another feature.
constexpr int kBorder = 16;               // ORB edge threshold + 1: keypoints need this margin in a crop
constexpr int kMinKeypoints = 8;          // distinctive keypoints the keyframe neighbourhood needs
constexpr int kMinInliers = 8;            // RANSAC similarity inliers
constexpr double kInlierRatio = .35;      // inliers / ratio-tested matches
constexpr double kSupport = .05;          // inliers / keyframe keypoints (real footage repeats ~10-30%)
constexpr double kSpread = .6;            // inlier extent (between inliers) / keyframe keypoint extent, per axis
constexpr double kSpreadNear = .4;        // the same, for a match where the motion prediction expects it
// "Near the prediction": within twice the pattern's larger half extent (at least 12 px). An
// occluder entering the keyframe's neighbourhood leaves only part of it to match later, so a
// match at the predicted place needs less coverage than a jump elsewhere. The inliers must
// still surround the feature on both axes: a consensus on one side of it is the motion of
// whatever lies there (a moving occluder), not the feature's (it would follow the occluder onto
// a look-alike, e.g. the next window of a facade).
double near_radius(cv::Size half) { return std::max(12., 2. * std::max(half.width, half.height)); }
// The one exception: an estimate on the pre-loss prediction itself, within max(2 px, 20% of the
// pattern half extent) per axis. There a one-sided consensus is the visible part of a partly
// occluded feature (a look-alike reached by an occluder's motion lies a feature period away),
// and the spread is measured from the feature, so the visible side alone must cover it.
cv::Point2d one_sided_zone(cv::Size half) { return {std::max(2., .2 * half.width), std::max(2., .2 * half.height)}; }
constexpr double kRatio = .8;             // Lowe ratio test
constexpr double kRansacPx = 3;           // reprojection threshold, source px
constexpr double kMinScale = .8, kMaxScale = 1.25;
constexpr double kMaxRotation = 25;       // degrees
constexpr double kAppearance = .85;       // ZNCC of the refined pattern against the keyframe template
// The sub-pixel refinement may only polish the geometric consensus: a pattern sliding along a
// weak edge (aperture problem) by more than this is a mis-registration, not a match (px).
constexpr double kConsensus = 1.5;
constexpr double kMaxReach = 640;         // search crop half size cap, source px
// Frame tiles: fixed 192 px cells on the source grid, each detected with a 24 px apron (the
// ORB border at the coarsest of its 3 levels) and the keypoint density of a 1,000-feature
// default search crop.
constexpr int kTile = 192, kTileApron = 24, kTileFeatures = 350;
std::atomic<std::size_t> live{};

// Half size of the described neighbourhood: the context that tells a feature from a look-alike.
double context_half(cv::Size half) { return std::clamp(3. * std::max(half.width, half.height), 32., 160.); }
cv::Ptr<cv::ORB> orb(int features) { return cv::ORB::create(features, 1.2f, 3, kBorder - 1, 0, 2, cv::ORB::HARRIS_SCORE, kBorder - 1, 7); }
cv::Rect crop(const core::ImagePixels& image, core::Point center, double reach) {
  const int r = static_cast<int>(std::ceil(reach)) + kBorder;
  return cv::Rect(static_cast<int>(std::floor(center.x)) - r, static_cast<int>(std::floor(center.y)) - r, 2 * r + 1, 2 * r + 1) &
      cv::Rect(0, 0, static_cast<int>(image.width), static_cast<int>(image.height));
}
struct Keyframe final : core::AnalysisKeyframe {
  std::shared_ptr<const Reference> reference; // the pattern's appearance on the keyframe
  std::vector<cv::Point2f> points;            // keypoints relative to the feature (source px)
  cv::Mat descriptors;                        // ORB, one row per point
  cv::Size half;
  cv::Point2f spread; // extent of the keypoints around the feature
  std::size_t size{};  // bytes it holds
  std::size_t bytes{}; // admitted bytes (released with it)
  std::shared_ptr<void> ledger;
  Keyframe() = default;
  Keyframe(const Keyframe&) = delete;
  Keyframe& operator=(const Keyframe&) = delete;
  ~Keyframe() override { live -= bytes; }
};
// The two nearest train descriptors of each query descriptor (32-byte ORB, Hamming); the first
// of equal nearest ones wins. A popcount loop: OpenCV's generic k-NN dispatch costs several
// times more per pair, and relocalisation matches many lost tracks per frame.
struct Nearest final { int index{-1}, best{std::numeric_limits<int>::max()}, second{std::numeric_limits<int>::max()}; };
void consider(Nearest& n, int index, int distance) noexcept {
  if (distance < n.best) { n.second = n.best; n.best = distance; n.index = index; }
  else if (distance < n.second) n.second = distance;
}
std::array<std::uint64_t, 4> words(const cv::Mat& descriptors, int row) noexcept {
  std::array<std::uint64_t, 4> result; std::memcpy(result.data(), descriptors.ptr(row), sizeof result); return result;
}
std::vector<Nearest> nearest_two_portable(const cv::Mat& query, const cv::Mat& train) {
  std::vector<Nearest> result(std::size_t(query.rows));
  for (int i = 0; i < query.rows; ++i) {
    const auto a = words(query, i);
    for (int j = 0; j < train.rows; ++j) {
      const auto b = words(train, j);
      consider(result[std::size_t(i)], j, std::popcount(a[0] ^ b[0]) + std::popcount(a[1] ^ b[1]) + std::popcount(a[2] ^ b[2]) + std::popcount(a[3] ^ b[3]));
    }
  }
  return result;
}
#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
__attribute__((target("popcnt"))) std::vector<Nearest> nearest_two_popcnt(const cv::Mat& query, const cv::Mat& train) {
  std::vector<Nearest> result(std::size_t(query.rows));
  for (int i = 0; i < query.rows; ++i) {
    const auto a = words(query, i);
    for (int j = 0; j < train.rows; ++j) {
      const auto b = words(train, j);
      consider(result[std::size_t(i)], j, __builtin_popcountll(a[0] ^ b[0]) + __builtin_popcountll(a[1] ^ b[1]) +
          __builtin_popcountll(a[2] ^ b[2]) + __builtin_popcountll(a[3] ^ b[3]));
    }
  }
  return result;
}
#endif
std::vector<Nearest> nearest_two(const cv::Mat& query, const cv::Mat& train) {
  if (query.cols != 32 || train.cols != 32 || query.type() != CV_8U || train.type() != CV_8U)
    throw std::runtime_error("Relocalisation expects 32-byte ORB descriptors");
#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
  static const bool popcnt = __builtin_cpu_supports("popcnt");
  if (popcnt) return nearest_two_popcnt(query, train);
#endif
  return nearest_two_portable(query, train);
}
// Where a request searches: around its prediction, by the keyframe context, twice its search
// box and the motion expected during the gap.
cv::Rect search_crop(const core::ImagePixels& image, const Keyframe& key, const core::AnalysisReacquire& request) {
  const double reach = context_half(key.half) + 2 * std::max(request.search.x, request.search.y) + std::max(0., request.reach);
  return crop(image, request.predicted, std::min(reach, kMaxReach));
}
} // namespace
std::size_t keyframe_bytes() noexcept { return live.load(); }
std::string reacquire_provenance() {
  return "reacquisition: ORB 15px/3 levels on a +-clamp(3r,32,160)px keyframe neighbourhood, frame keypoints per 192px tile "
         "(24px apron, 350 features), ratio .8, RANSAC similarity 3px >=8 inliers (>=35% of matches, >=5% of keyframe keypoints) "
         "surrounding the feature on both axes over >=60% of the keypoint extent (>=40% within max(12px,2r) of the motion "
         "prediction; one-sided from the feature within max(2px,.2r) per axis of it), scale .8-1.25, rotation <=25deg, keyframe ZNCC >=.85 after a refinement of <=1.5px; window 1 s (<=60 frames)";
}
cv::Size keyframe_half(const core::AnalysisKeyframe& keyframe) noexcept {
  const auto* key = dynamic_cast<const Keyframe*>(&keyframe);
  return key ? key->half : cv::Size(4, 4);
}
std::shared_ptr<core::AnalysisKeyframe> build_keyframe(const core::ImagePixels& image, core::Point position, core::TrackingExtent pattern) {
  const auto half = pattern_half(pattern);
  const double context = context_half(half);
  const auto roi = crop(image, position, context);
  if (roi.area() <= 0) return nullptr;
  const auto gray = channel(image, roi);
  const cv::Point2d local(position.x - roi.x, position.y - roi.y);
  if (!inside(gray, local, half)) return nullptr;
  std::vector<cv::KeyPoint> keypoints; cv::Mat descriptors;
  orb(200)->detectAndCompute(gray, cv::noArray(), keypoints, descriptors);
  auto key = std::make_shared<Keyframe>();
  key->half = half;
  for (int i = 0; i < static_cast<int>(keypoints.size()); ++i) {
    // OpenCV keypoints address pixel centres at integers; source positions at +.5.
    const double dx = keypoints[std::size_t(i)].pt.x + .5 - local.x, dy = keypoints[std::size_t(i)].pt.y + .5 - local.y;
    if (std::abs(dx) > context || std::abs(dy) > context) continue;
    key->points.emplace_back(float(dx), float(dy)); key->descriptors.push_back(descriptors.row(i));
  }
  if (static_cast<int>(key->points.size()) < kMinKeypoints) {
    if (vecto::platform::environment_set("VECTO_TRACKING_REACQUIRE_TRACE"))
      std::fprintf(stderr, "reacquire keyframe at %.1f,%.1f: %zu keypoints, too few to relocalise\n", position.x, position.y, key->points.size());
    return nullptr;
  }
  auto low = key->points.front(), high = low;
  for (const auto& p : key->points) { low.x = std::min(low.x, p.x); high.x = std::max(high.x, p.x); low.y = std::min(low.y, p.y); high.y = std::max(high.y, p.y); }
  key->spread = high - low;
  key->reference = std::make_shared<const Reference>(gray, local, half);
  if (!key->reference->solvable) return nullptr;
  key->size = sizeof(Keyframe) + sizeof(Reference) + key->descriptors.total() * key->descriptors.elemSize() +
      key->points.size() * sizeof(cv::Point2f) + 3 * key->reference->normalized.total() * sizeof(float);
  return key;
}
bool admit_keyframe(core::AnalysisKeyframe& keyframe) {
  auto* key = dynamic_cast<Keyframe*>(&keyframe);
  if (!key || key->bytes) return key != nullptr;
  auto current = live.load();
  do { if (current + key->size > kKeyframeBudget) return false; } while (!live.compare_exchange_weak(current, current + key->size));
  key->bytes = key->size; // ~Keyframe releases the admitted bytes, also when the ledger refuses
  key->ledger = core::PlaybackCache::instance().reserve(key->size, false);
  return bool(key->ledger);
}
FrameTiles::FrameTiles(const core::ImagePixels& image)
    : image_(&image), frame_(image.source_frame), image_width_(image.width), image_height_(image.height) {
  columns_ = (static_cast<int>(image.width) + kTile - 1) / kTile; rows_ = (static_cast<int>(image.height) + kTile - 1) / kTile;
  tiles_.resize(std::size_t(columns_) * std::size_t(rows_));
}
bool FrameTiles::rebind(const core::ImagePixels& image) noexcept {
  if (image.source_frame != frame_ || image.width != image_width_ || image.height != image_height_) return false;
  image_ = &image;
  return true;
}
std::vector<int> FrameTiles::cover(const core::AnalysisReacquire& request) const {
  const auto* key = dynamic_cast<const Keyframe*>(request.keyframe.get());
  std::vector<int> result;
  if (!key) return result;
  const auto roi = search_crop(*image_, *key, request);
  if (roi.area() <= 0) return result;
  for (int row = roi.y / kTile; row <= (roi.y + roi.height - 1) / kTile; ++row)
    for (int column = roi.x / kTile; column <= (roi.x + roi.width - 1) / kTile; ++column) result.push_back(row * columns_ + column);
  return result;
}
void FrameTiles::detect(int index) {
  auto& tile = tiles_.at(std::size_t(index));
  if (tile.detected) return;
  const cv::Rect core((index % columns_) * kTile, (index / columns_) * kTile, kTile, kTile);
  const auto frame = cv::Rect(0, 0, static_cast<int>(image_->width), static_cast<int>(image_->height));
  const auto padded = cv::Rect(core.x - kTileApron, core.y - kTileApron, kTile + 2 * kTileApron, kTile + 2 * kTileApron) & frame;
  const auto gray = channel(*image_, padded);
  std::vector<cv::KeyPoint> keypoints; cv::Mat descriptors;
  orb(kTileFeatures)->detectAndCompute(gray, cv::noArray(), keypoints, descriptors);
  for (int i = 0; i < static_cast<int>(keypoints.size()); ++i) {
    // Each keypoint belongs to the one tile whose core holds it.
    const cv::Point2f p(keypoints[std::size_t(i)].pt.x + float(padded.x), keypoints[std::size_t(i)].pt.y + float(padded.y));
    if (p.x < float(core.x) || p.y < float(core.y) || p.x >= float(core.x + core.width) || p.y >= float(core.y + core.height)) continue;
    tile.points.emplace_back(p.x + .5f, p.y + .5f); tile.descriptors.push_back(descriptors.row(i));
  }
  tile.detected = true;
}
core::AnalysisMatch reacquire_feature(const FrameTiles& tiles, const core::AnalysisReacquire& request) {
  // VECTO_TRACKING_REACQUIRE_TRACE: why each attempt was refused or accepted (diagnostics).
  static const bool trace = vecto::platform::environment_set("VECTO_TRACKING_REACQUIRE_TRACE");
  const auto& image = tiles.image();
  const auto pts = image.source_frame ? image.source_frame->pts : -1;
  core::AnalysisMatch result;
  result.position = request.predicted; result.loss = core::AnalysisLoss::changed;
  const auto* key = dynamic_cast<const Keyframe*>(request.keyframe.get());
  if (!key) return result;
  const auto roi = search_crop(image, *key, request);
  if (roi.area() <= 0) return result;
  // The frame keypoints inside the search crop, from its tiles in tile order (crop coordinates).
  std::vector<cv::Point2f> found; cv::Mat descriptors;
  for (const auto index : tiles.cover(request)) {
    const auto& tile = tiles.tile(index);
    for (int i = 0; i < static_cast<int>(tile.points.size()); ++i) {
      const auto& p = tile.points[std::size_t(i)];
      if (p.x < float(roi.x) || p.y < float(roi.y) || p.x >= float(roi.x + roi.width) || p.y >= float(roi.y + roi.height)) continue;
      found.emplace_back(p.x - float(roi.x), p.y - float(roi.y)); descriptors.push_back(tile.descriptors.row(i));
    }
  }
  if (static_cast<int>(found.size()) < kMinInliers) return result;
  const auto nearest = nearest_two(key->descriptors, descriptors);
  // Ratio-tested, one-to-one: each frame keypoint keeps its closest keyframe match.
  std::vector<cv::DMatch> best(found.size(), cv::DMatch(-1, -1, std::numeric_limits<float>::max()));
  for (int query = 0; query < static_cast<int>(nearest.size()); ++query) {
    const auto& candidate = nearest[std::size_t(query)];
    if (candidate.index < 0 || !(double(candidate.best) < kRatio * double(candidate.second))) continue;
    auto& slot = best[std::size_t(candidate.index)];
    if (float(candidate.best) < slot.distance) slot = cv::DMatch(query, candidate.index, float(candidate.best));
  }
  std::vector<cv::Point2f> from, to;
  for (const auto& match : best) {
    if (match.queryIdx < 0) continue;
    from.push_back(key->points[std::size_t(match.queryIdx)]);
    to.push_back(found[std::size_t(match.trainIdx)]);
  }
  if (static_cast<int>(from.size()) < kMinInliers) {
    if (trace) std::fprintf(stderr, "reacquire pts %lld at %.1f,%.1f: refused, %zu ratio-tested matches of %zu keyframe keypoints (%zu found)\n",
        static_cast<long long>(pts), request.predicted.x, request.predicted.y, from.size(), key->points.size(), found.size());
    return result;
  }
  std::vector<unsigned char> mask;
  const cv::Mat transform = cv::estimateAffinePartial2D(from, to, mask, cv::RANSAC, kRansacPx, 2000, .995, 10);
  if (transform.empty()) return result;
  const double a = transform.at<double>(0, 0), b = transform.at<double>(1, 0);
  const double scale = std::hypot(a, b), rotation = std::abs(std::atan2(b, a)) * 180 / std::numbers::pi;
  int inliers{};
  double residual{};
  // Extent of the inliers themselves (keyframe coordinates, the feature at the origin).
  float left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest(), up = left, down = right;
  for (std::size_t i = 0; i < from.size(); ++i) {
    if (!mask[i]) continue;
    ++inliers;
    const auto& f = from[i];
    const double x = a * f.x - b * f.y + transform.at<double>(0, 2), y = b * f.x + a * f.y + transform.at<double>(1, 2);
    residual += std::hypot(x - to[i].x, y - to[i].y);
    left = std::min(left, f.x); right = std::max(right, f.x); up = std::min(up, f.y); down = std::max(down, f.y);
  }
  // Enough of the keyframe's neighbourhood must agree, and the inliers must surround the
  // feature across that neighbourhood: a look-alike with different surroundings, a repeated
  // texture (ratio-tested away) or a moving occluder on one side never reaches these counts.
  const cv::Point2d estimate(transform.at<double>(0, 2), transform.at<double>(1, 2));
  const cv::Point2d offset(estimate.x + roi.x - request.predicted.x, estimate.y + roi.y - request.predicted.y);
  const auto zone = one_sided_zone(key->half);
  const bool on_prediction = std::abs(offset.x) <= zone.x && std::abs(offset.y) <= zone.y;
  const bool near = std::hypot(offset.x, offset.y) <= near_radius(key->half);
  const double spread = near ? kSpreadNear : kSpread;
  const bool two_sided = left < 0 && right > 0 && up < 0 && down > 0;
  // Between the inliers, or from the feature on the prediction (identical when they surround it).
  if (on_prediction && inliers) { left = std::min(left, 0.f); right = std::max(right, 0.f); up = std::min(up, 0.f); down = std::max(down, 0.f); }
  const bool surrounded = on_prediction || two_sided;
  if (inliers < kMinInliers || inliers < kInlierRatio * double(from.size()) || inliers < kSupport * double(key->points.size()) ||
      scale < kMinScale || scale > kMaxScale || rotation > kMaxRotation || !surrounded ||
      right - left < spread * key->spread.x || down - up < spread * key->spread.y) {
    if (trace) std::fprintf(stderr, "reacquire pts %lld at %.1f,%.1f: refused, inliers %d of %zu matches/%zu keypoints, spread %.2f/%.2f, sides x %.0f..%.0f y %.0f..%.0f, scale %.3f, rotation %.1f, estimate %.1f,%.1f%s\n",
        static_cast<long long>(pts), request.predicted.x, request.predicted.y, inliers, from.size(), key->points.size(),
        key->spread.x > 0 && inliers ? (right - left) / key->spread.x : 0., key->spread.y > 0 && inliers ? (down - up) / key->spread.y : 0.,
        inliers ? double(left) : 0., inliers ? double(right) : 0., inliers ? double(up) : 0., inliers ? double(down) : 0., scale, rotation,
        estimate.x + roi.x, estimate.y + roi.y, on_prediction ? " (on prediction)" : near ? " (near)" : "");
    return result;
  }
  const auto gray = channel(image, roi);
  auto refined = estimate;
  const auto similarity = key->reference->refine(gray, refined);
  if (!std::isfinite(similarity) || similarity < kAppearance || !inside(gray, refined, key->half) ||
      std::hypot(refined.x - estimate.x, refined.y - estimate.y) > kConsensus) {
    if (trace) std::fprintf(stderr, "reacquire pts %lld at %.1f,%.1f: refused by appearance, ZNCC %.3f, correction %.2f px (inliers %d)\n",
        static_cast<long long>(pts), request.predicted.x, request.predicted.y, similarity, std::hypot(refined.x - estimate.x, refined.y - estimate.y), inliers);
    return result;
  }
  if (trace) std::fprintf(stderr, "reacquire pts %lld at %.1f,%.1f: accepted at %.2f,%.2f (estimate %.2f,%.2f%s), inliers %d of %zu keypoints, ZNCC %.3f\n",
      static_cast<long long>(pts), request.predicted.x, request.predicted.y, refined.x + roi.x, refined.y + roi.y, estimate.x + roi.x,
      estimate.y + roi.y, on_prediction ? (two_sided ? ", on prediction" : ", on prediction, one-sided") : near ? ", near" : "", inliers, key->points.size(), similarity);
  result.position = {refined.x + roi.x, refined.y + roi.y};
  result.valid = true; result.loss = core::AnalysisLoss::none;
  result.quality = static_cast<float>(std::clamp(similarity, 0., 1.));
  result.error = static_cast<float>(residual / inliers);
  result.reference = key->reference;
  return result;
}
} // namespace vecto::motion_analysis
