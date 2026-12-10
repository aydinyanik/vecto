#pragma once
// The known lens at the analyzer boundary (TRACK-002; spec 11.2, 12.1, 12.2; private to
// src/motion_analysis). With an active calibration every analysed frame is resampled once into the
// lens's ideal (undistorted) domain on a canvas that holds the whole raw frame, so point and planar
// estimation run where a plane is a homography; every position the analyzer receives or returns
// stays raw source px and crosses the boundary through the shared optical function
// (core::tracking_lens_distort / undistort). The ideal frames' masks mark everything outside the
// raw frame unusable (plus the analysis masks); their masked box and coverage stay the analysis
// masks' own, so points away from a mask keep the unmasked path. The canvas pixels outside the raw
// frame (replicated border smear) are also flagged in outside(): every point path reads it, so a
// pattern reaching them is lost at the frame edge as on raw footage (review M2). Without analysis
// masks every frame shares one mask (the frame validity), built with the maps.
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <opencv2/core.hpp>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace vecto::motion_analysis {
class LensDomain final {
 public:
  void set(const core::TrackingLens&);
  [[nodiscard]] bool active() const noexcept { return active_; }
  // The frame the analysis reads: `raw` itself without an active lens, else its ideal resampling
  // (kept for the last few frames, so the same source frame always yields the same object).
  [[nodiscard]] std::shared_ptr<const core::ImagePixels> image(const core::ImagePixels& raw);
  // The analysed frame's mask in the analysis domain (`raw_mask` may be null: then null without a lens).
  [[nodiscard]] std::shared_ptr<const core::AnalysisMask> mask(const core::ImagePixels& raw, std::shared_ptr<const core::AnalysisMask> raw_mask);
  // The canvas pixels whose source lies outside the raw frame (null without an active lens or
  // before the first frame). Stable until the lens or the frame size changes.
  [[nodiscard]] const core::PixelCoverage* outside() const noexcept { return active_ && maps_ ? maps_->outside.get() : nullptr; }
  // A raw box's half extents at a raw position in canvas px (review M3): the axis-aligned extent of
  // the box mapped by the undistortion's local Jacobian J, |J| applied to (w, h). Unchanged without
  // a lens (or where the Jacobian is undefined).
  [[nodiscard]] core::TrackingExtent to_canvas(core::Point raw, core::TrackingExtent half) const noexcept;
  // Raw source px <-> analysis canvas px (identity without an active lens). to_canvas: none outside
  // the lens's invertible area.
  [[nodiscard]] std::optional<core::Point> to_canvas(core::Point raw) const noexcept;
  [[nodiscard]] core::Point to_raw(core::Point canvas) const noexcept;
  [[nodiscard]] core::SurfaceQuad to_raw(const core::SurfaceQuad&) const noexcept;
  [[nodiscard]] std::optional<core::SurfaceQuad> to_canvas(const core::SurfaceQuad&) const noexcept;
 private:
  struct Maps final {
    std::uint32_t width{}, height{}; // raw size
    cv::Point origin; cv::Size canvas;
    cv::Mat map1, map2; // fixed-point remap tables canvas -> raw
    cv::Mat inside;     // 255 where the canvas pixel comes from inside the raw frame
    std::shared_ptr<const core::PixelCoverage> outside; // the canvas pixels outside the raw frame
    std::shared_ptr<const core::AnalysisMask> frame; // every frame's mask without analysis masks
    std::shared_ptr<void> accounting;
  };
  const Maps& maps(std::uint32_t width, std::uint32_t height);
  core::TrackingLens lens_;
  bool active_{};
  std::mutex mutex_;
  std::unique_ptr<Maps> maps_;
  std::vector<std::pair<core::SourceFrameId, std::shared_ptr<const core::ImagePixels>>> images_;
  std::vector<std::pair<core::SourceFrameId, std::shared_ptr<const core::AnalysisMask>>> masks_;
};
} // namespace vecto::motion_analysis
