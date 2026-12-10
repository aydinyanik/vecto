#pragma once
// Application boundary; optional analysis adapters keep all third-party types private.
#include "vecto/core/motion_tracking.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <vector>
namespace vecto::core {
struct ImagePixels;
// The analyzer's 8-bit luma of an exact decoded frame at source resolution:
// managed linear-sRGB luminance (Rec. 709 weights) of the half-float working
// pixels, unpremultiplied, square-root encoded and rounded to 8 bits. Decoders
// derive it from the frame's own Y'CbCr planes, so analysis needs no RGBA
// working image; frames without it are converted by the analyzer itself.
struct AnalysisLuma final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> bytes; // row-major, width bytes per row
};
// Implemented by external frame images (ImagePixels::external) that carry it.
class AnalysisLumaCarrier {
 public:
  virtual ~AnalysisLumaCarrier() = default;
  [[nodiscard]] virtual std::shared_ptr<const AnalysisLuma> analysis_luma() const noexcept = 0;
};
// Implemented by external frame images that can give their picture at a reduced size without
// making working pixels (a decoded video frame converts its own planes).
class ReducedColorCarrier {
 public:
  virtual ~ReducedColorCarrier() = default;
  // sRGB bytes, three per pixel, area-averaged from the unrotated source_width x source_height
  // picture to width x height. False where the frame cannot (HDR encodings, another size): the
  // caller then uses the working pixels.
  [[nodiscard]] virtual bool reduced_srgb(std::uint32_t source_width, std::uint32_t source_height, std::uint32_t width,
      std::uint32_t height, std::vector<std::uint8_t>& rgb) const = 0;
};
// The frame's carried luma when it matches the image size, otherwise null.
[[nodiscard]] std::shared_ptr<const AnalysisLuma> analysis_luma(const ImagePixels&) noexcept;
// Opaque per-point appearance reference owned by the analyzer (drift-corrected
// template). A run starts without one; each match returns the reference to use
// for the next frame, so batches stay stateless and the analyzer reusable.
struct AnalysisReference { virtual ~AnalysisReference() = default; };
// Why a match is not a valid observation. budget: the feature could not be relocalised because
// the bounded keyframe budget was full when it was lost (too many tracks lost at once). masked:
// analysis masks cover too much of the pattern or region (it relocalises once clear again).
enum class AnalysisLoss : std::uint8_t { none, texture, edge, motion, changed, unreliable, budget, masked };
struct AnalysisPoint final {
  Point position; TrackingExtent pattern{10, 10}, search{40, 40};
  std::shared_ptr<const AnalysisReference> reference;
};
struct AnalysisMatch final {
  Point position; float quality{}, error{}; bool valid{};
  AnalysisLoss loss{AnalysisLoss::none};
  std::shared_ptr<const AnalysisReference> reference;
};
// Automatic pattern/search half extents in source pixels (square by default).
struct AnalysisRegion final { TrackingExtent pattern, search; bool weak_texture{}; };
// Opaque relocalisation reference of a lost feature, built from its last valid frame (the
// keyframe): descriptors of the pattern's neighbourhood and its appearance template. Lives in
// the analyzer's bounded disposable keyframe budget, never in document state.
struct AnalysisKeyframe { virtual ~AnalysisKeyframe() = default; };
// Opaque relocalisation features of one frame (e.g. its detected keypoints) that several
// reacquire calls on that frame share; owned by the caller for that frame only.
struct AnalysisFrameFeatures { virtual ~AnalysisFrameFeatures() = default; };
// A keyframe request's outcome: null without one; `budget` tells a refusal by the bounded
// keyframe budget (admitted in request order, so a batch decides deterministically) from a
// neighbourhood with too little distinctive detail.
struct AnalysisKeyframeResult final {
  std::shared_ptr<const AnalysisKeyframe> keyframe;
  bool budget{};
};
// One lost feature to relocalise on a later frame.
struct AnalysisReacquire final {
  std::shared_ptr<const AnalysisKeyframe> keyframe;
  Point predicted; // expected position on the frame (last valid position + motion)
  TrackingExtent search; // the track's own search box
  double reach{}; // additional search reach (source px) for motion during the gap
};
// Surface (planar) tracking. A lane's opaque analyzer state: the key's photometric template over
// the tracking region (minus the exclusion), the current homography from the key to the last
// frame, and an internal reference refreshed from recent good frames (never document state).
struct AnalysisSurfaceState { virtual ~AnalysisSurfaceState() = default; };
// The key a surface lane tracks against: its corners on the key image and the track's settings.
// `refine` false fits the frame-to-frame feature homography alone (diagnostics: the drift the
// direct refinement removes).
struct AnalysisSurfaceKey final {
  SurfaceQuad corners;
  SurfaceTrackSettings settings;
  bool refine{true};
};
struct AnalysisSurfaceStep final {
  std::shared_ptr<const AnalysisSurfaceState> state;
  // The previous image is not the frame before this one (Enabled turned on again after excluded
  // frames): relocalise from the held homography by direct refinement alone.
  bool relocalise{};
};
// quality: the normalised cross-correlation of the region with the reference it was refined
// against; error (source px): RMS residual of the frame's feature motion under the final fit (no
// features: the photometric residual in px-equivalent units), at least the drift check's corner
// difference. reference: the fit came from the internal reference (diagnostics).
struct AnalysisSurfaceMatch final {
  SurfaceQuad corners{};
  float quality{}, error{};
  bool valid{};
  bool reference{};
  AnalysisLoss loss{AnalysisLoss::none};
  std::shared_ptr<const AnalysisSurfaceState> state; // the state for the next frame
};
// Automatic features (TRACK-003 Camera Track): well-spread corners to start new tracks on a frame.
// The frame is split into columns x rows buckets that each receive an even share of count +
// existing; no feature lands within `spacing` of an existing one, on a masked pixel, within
// `margin` of the frame edge or on a texture weaker than 1 % of the frame's strongest corner.
struct AnalysisFeatureRequest final {
  std::size_t count{};          // new features wanted
  std::vector<Point> existing;  // positions already tracked on this frame (source px)
  double spacing{16};           // minimum distance between features, source px
  double margin{16};            // distance from the frame edge, source px
  unsigned columns{8}, rows{8}; // spatial buckets
};
// Resolution-scaled default for a source of this size (no pixels needed).
[[nodiscard]] AnalysisRegion tracking_default_region(unsigned width, unsigned height);
// The default limited by the frame edge so the pattern starts inside the source.
[[nodiscard]] AnalysisRegion tracking_default_region(unsigned width, unsigned height, Point position);
// A run's analysis masks (spec 9): an analysed frame's usable pixels at its resolution (null: none).
using AnalysisMaskSource = std::function<std::shared_ptr<const AnalysisMask>(const ImagePixels&)>;
class MotionAnalyzer {
 public:
  virtual ~MotionAnalyzer() = default;
  virtual void set_extra_lanes(unsigned) {}
  // Analysis inputs of a run (TRACK-002). Masks: point and surface fits read only usable pixels
  // (the source is asked once per analysed frame on the calling thread). Lens: every position
  // passed in and returned stays raw source px; estimation runs in the lens's ideal domain.
  virtual void set_masks(AnalysisMaskSource) {}
  virtual void set_lens(const TrackingLens&) {}
  // Runtime profiling diagnostics for prepared-frame cache reuse.
  struct PreparationCounts { std::size_t grayscale{}, pyramids{}; };
  [[nodiscard]] virtual PreparationCounts preparation_counts() const { return {}; }
  virtual std::vector<AnalysisMatch> track(const ImagePixels&, const ImagePixels&,
      std::span<const AnalysisPoint>, std::stop_token) = 0;
  // Relocalisation after a loss. keyframes: each feature (position, pattern) on its last valid
  // frame (null: too little distinctive detail, or the bounded keyframe budget is full; such a
  // track stays lost). reacquire: accepts a match
  // only with ratio-tested descriptor matches, a RANSAC similarity of enough inliers that
  // surround the feature, and an appearance check against the keyframe template, then
  // refines it to sub-pixel accuracy; otherwise the match stays invalid.
  [[nodiscard]] virtual std::vector<AnalysisKeyframeResult> keyframes(const ImagePixels&, std::span<const AnalysisPoint>);
  // `features`: when given, the frame's detection work is reused from (and kept in) it for later
  // requests on the same image (the caller passes it only for that image).
  virtual std::vector<AnalysisMatch> reacquire(const ImagePixels&, std::span<const AnalysisReacquire>, std::stop_token,
      std::shared_ptr<AnalysisFrameFeatures>* features = nullptr);
  // track() for `points` and reacquire() on `second` for `requests` in one parallel batch:
  // relocalising earlier losses needs nothing from this frame pair's tracking, so both share
  // the analysis lanes instead of running one after the other. Results equal the separate calls;
  // `features` carries the detection work on `second` to later reacquire() calls on it.
  struct TrackAndReacquire final {
    std::vector<AnalysisMatch> tracked, reacquired;
    std::shared_ptr<AnalysisFrameFeatures> features;
  };
  virtual TrackAndReacquire track_and_reacquire(const ImagePixels& first, const ImagePixels& second,
      std::span<const AnalysisPoint> points, std::span<const AnalysisReacquire> requests, std::stop_token);
  // Surface lanes: the key state (null: the region has too little of the frame or detail) and one
  // frame step for every lane in one parallel batch (results equal separate calls).
  [[nodiscard]] virtual std::shared_ptr<const AnalysisSurfaceState> surface_key(const ImagePixels& key, const AnalysisSurfaceKey&);
  virtual std::vector<AnalysisSurfaceMatch> track_surfaces(const ImagePixels& previous, const ImagePixels& next,
      std::span<const AnalysisSurfaceStep>, std::stop_token);
  // A lane continuing from a tracked sample (not a key): `key` (surface_key() on the key's own
  // frame) with the homography from the key's quad to the sample's `corners` on `start`, and that
  // frame as the first internal reference. Null: unusable.
  [[nodiscard]] virtual std::shared_ptr<const AnalysisSurfaceState> surface_resume(const std::shared_ptr<const AnalysisSurfaceState>& key,
      const SurfaceQuad& corners, const ImagePixels& start);
  // Entering excluded frames after `last` (the last valid frame): the state that keeps what the
  // relocalisation on the next enabled frame needs (the input state when nothing is kept).
  [[nodiscard]] virtual std::shared_ptr<const AnalysisSurfaceState> surface_hold(const std::shared_ptr<const AnalysisSurfaceState>&,
      const ImagePixels& last);
  // Pattern/search radii for a feature at `position`: the resolution default,
  // enlarged where the local texture is weak and limited by the frame edge.
  // Without exact CPU pixels it returns the resolution default.
  [[nodiscard]] virtual AnalysisRegion suggest_region(const ImagePixels& image, Point position) const;
  // Automatic features on `image` (raw source px; the run's analysis masks apply). Without exact CPU
  // pixels: none.
  [[nodiscard]] virtual std::vector<Point> detect_features(const ImagePixels&, const AnalysisFeatureRequest&) { return {}; }
  // Matched positions of two frames (raw source px, index for index): which of them agree with one
  // epipolar geometry (robust fundamental matrix within `threshold` px, in the run's lens domain).
  // Without the analysis adapter, or with fewer than eight matches: none.
  [[nodiscard]] virtual std::vector<bool> epipolar_inliers(std::span<const Point> a, std::span<const Point>, double) const {
    return std::vector<bool>(a.size(), false);
  }
  [[nodiscard]] virtual std::string provenance() const = 0;
};
using MotionAnalyzerFactory = std::function<std::unique_ptr<MotionAnalyzer>()>;
void install_motion_analyzer(MotionAnalyzerFactory);
[[nodiscard]] bool motion_analysis_available();
[[nodiscard]] std::unique_ptr<MotionAnalyzer> make_motion_analyzer();
} // namespace vecto::core
