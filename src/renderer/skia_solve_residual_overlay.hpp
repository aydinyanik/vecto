#pragma once
// The camera solve's residual overlay (TRACK-004 T4c; motion-tracking.md 11.5): for the displayed frame each
// solved observation's residual, a line from the observed position the solve read towards its reprojected
// landmark, kSolveResidualMagnify times longer than the error (at least kSolveResidualScreenMagnify screen px per px of
// error when zoomed out; on screen at most kSolveResidualScreenCap px, a longer one ends in an arrowhead), in its error
// band's colour (the point cloud's
// bands, decided on the GPU from the drawn residual); an observation the solve rejected as an outlier is drawn
// thin (it does not shape the solve); observations disabled since the solve are dashed and those whose sample
// was edited since are dotted, both in the marker colour. Under the lines, the residual heat: the plate's cells
// coloured by their mean inlier error over the solved range.
//
// The line vertices (landmark, observed position, quad corner and the outlier flag) are built once per residual
// set and grouped by solved frame, their bytes reserved in the shared RAM ledger (96 B per observation; refused:
// no lines, `refused()`), and uploaded once per GPU context with the copy reserved in the GPU budget (refused:
// the frame's lines are drawn on the CPU). A frame draws its contiguous range through the frame's solved camera,
// the solve's lens and the plate homography in the mesh program (the shared lens equation, skia_lens_optics.hpp):
// no per-observation CPU work per frame and no readback. A raster canvas projects the frame's range on the CPU
// with the same model (solve_view_source).
#include "tracking_overlay.hpp"
#include "vecto/core/camera_solve_errors.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class SkCanvas;
namespace vecto::renderer {
struct CanvasBackgroundPalette;
inline constexpr float kSolveResidualMagnify = 20;
// The screen floor of that magnification (WRAP-A #18): zoomed out, a line is at least this many logical px long per
// px of error, so short residuals and their dotted (edited), dashed (disabled) and thin (outlier) styles stay
// legible at fit-to-view; from about 120 % zoom the plain kSolveResidualMagnify applies. One uniform per frame.
inline constexpr float kSolveResidualScreenMagnify = 24;
// The on-screen length cap of a residual line (WRAP-A fix #18), logical px at any zoom: a longer line (a large error, or
// the floor above at fit-to-view) is drawn this long and ends in an arrowhead, so it reads as "longer than shown"; its
// hit area follows the drawn line. Keeps dense frames legible and the residual pick areas short.
inline constexpr float kSolveResidualScreenCap = 44;
[[nodiscard]] inline float solve_residual_cap(double device_scale) noexcept { return float(kSolveResidualScreenCap * device_scale); }
// The magnification for a plate drawn at `device_per_source` physical device px per source px (0: unknown).
[[nodiscard]] inline float solve_residual_magnify(double device_per_source, double device_scale) noexcept {
  if (!(device_per_source > 0) || !(device_scale > 0)) return kSolveResidualMagnify;
  const double floor = kSolveResidualScreenMagnify * device_scale / device_per_source;
  return float(floor > kSolveResidualMagnify ? floor : kSolveResidualMagnify);
}
// The drawn sets: every observation, the disabled marks and the edited marks.
enum class SolveResidualSet : std::uint8_t { lines, disabled, edited };
class SolveResidualBuffer final {
 public:
  // The drawn lines: CPU vertices (four per drawn entry, by solved frame) and, per camera, the range of
  // drawn lines and the entry each line shows.
  struct Lines;
  // `disabled` / `edited` (may be null): the observations to mark. `reuse`: a buffer of the same residuals whose
  // line vertices this one shares (only the marks are rebuilt when a repair or a sample edit changes them).
  SolveResidualBuffer(std::shared_ptr<const core::SolveResiduals>, std::shared_ptr<const core::SolveResidualMarks> disabled,
                      std::shared_ptr<const core::SolveResidualMarks> edited, const SolveResidualBuffer* reuse = nullptr);
  ~SolveResidualBuffer();
  SolveResidualBuffer(const SolveResidualBuffer&) = delete;
  SolveResidualBuffer& operator=(const SolveResidualBuffer&) = delete;
  [[nodiscard]] const core::SolveResiduals& residuals() const noexcept { return *residuals_; }
  [[nodiscard]] const std::shared_ptr<const core::SolveResiduals>& shared() const noexcept { return residuals_; }
  [[nodiscard]] const std::shared_ptr<const core::SolveResidualMarks>& disabled() const noexcept { return disabled_; }
  [[nodiscard]] const std::shared_ptr<const core::SolveResidualMarks>& edited() const noexcept { return edited_; }
  [[nodiscard]] const std::shared_ptr<const Lines>& lines(SolveResidualSet set = SolveResidualSet::lines) const noexcept;
  // The line vertices did not fit the shared RAM budget: no lines are drawn (the heat still is).
  [[nodiscard]] bool refused() const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept; // CPU bytes this buffer holds (shared line vertices included)
  // The entries drawn as lines of `set` on solved frame `camera`, for picking.
  [[nodiscard]] std::span<const std::uint32_t> drawn(std::size_t camera, SolveResidualSet set = SolveResidualSet::lines) const noexcept;
 private:
  std::shared_ptr<const core::SolveResiduals> residuals_;
  std::shared_ptr<const core::SolveResidualMarks> disabled_, edited_;
  std::shared_ptr<const Lines> lines_, disabled_lines_, edited_lines_;
};
// Bytes of residual line vertices one observation takes (CPU set and each GPU copy).
inline constexpr std::size_t kSolveResidualLineBytes = 96;
// Drops this thread's GPU line copies and heat images of residual sets nobody holds any more (the tracking
// overlay draw calls it every frame, so a closed document's copies never outlive it by more than a frame).
void release_solve_residual_caches();
void draw_solve_residuals(SkCanvas&, const SolveResidualBuffer&, const SolveResidualView&, const CanvasBackgroundPalette&, double device_scale);
// The drawn residual of entry `entry` on its frame in `view` (physical device px): from the observed position
// to the magnified end, at most `cap` device px long (0: no cap; `clamped`: it was cut there, the arrowhead's line);
// none when the landmark is hidden there.
struct SolveResidualSegment final { core::Point tracked, end; bool clamped{}; };
[[nodiscard]] std::optional<SolveResidualSegment> solve_residual_device(const core::SolveResiduals&, std::size_t entry, const PointCloudView&,
                                                                        float magnify, float cap = 0) noexcept;
// The reprojected landmark of entry `entry` (raw source px) in `view`.
[[nodiscard]] std::optional<core::Point> solve_residual_reprojected(const core::SolveResiduals&, std::size_t entry, const PointCloudView&) noexcept;
// Line half widths (halo, core), physical device px.
[[nodiscard]] inline float solve_residual_halo(double device_scale) noexcept { return float(2.25 * device_scale); }
[[nodiscard]] inline float solve_residual_core(double device_scale) noexcept { return float(0.9 * device_scale); }
} // namespace vecto::renderer
