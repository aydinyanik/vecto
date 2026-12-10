#pragma once
// Target-based lens calibration (TRACK-004 T4b; motion-tracking.md 11.4, 12.1, 12.2): a planar target
// (checkerboard or circle grid) filmed with the footage's lens, its detections, the coverage-driven
// frame selection, the coverage and residual maps, and the calibration result that becomes the
// tracker's Known lens. Framework-free; detection and the fit are the optional analysis adapter's
// (lens_calibrator.hpp), and the fit uses the one shared lens equation (lens_model.hpp).
//
// Positions are raw (lens-distorted) source pixels of the oriented frame, pixel centres at +0.5, in
// the target's layout order (calibration_target_layout). The target's plane coordinates are
// millimetres (the spacing only scales the recovered target distances; the lens is scale-free).
// Detections, selections and results are job/command data, never document state: only an applied
// lens (TrackingLens) is stored, on the tracker.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Checkerboard: `columns` x `rows` inner corners, `spacing` = the square size. Circle Grid: a
// symmetric grid of `columns` x `rows` circles at `spacing`. Asymmetric Circle Grid: `rows` rows of
// `columns` circles, every other row offset by half a step (the common printed pattern): circle (c, r)
// at ((2c + r mod 2) spacing, r spacing), so `spacing` is the row pitch, half a row's circle distance.
enum class CalibrationTargetKind : std::uint8_t { checkerboard, circle_grid, asymmetric_circle_grid };
inline constexpr std::array<std::string_view, 3> kCalibrationTargetLabels{"Checkerboard", "Circle Grid", "Asymmetric Circle Grid"};
inline constexpr std::uint32_t kCalibrationGridMin = 3, kCalibrationGridMax = 64;
inline constexpr double kCalibrationSpacingMin = .1, kCalibrationSpacingMax = 1000; // mm
struct CalibrationTarget final {
  CalibrationTargetKind kind{CalibrationTargetKind::checkerboard};
  std::uint32_t columns{9}, rows{6};
  double spacing{25};
  friend bool operator==(const CalibrationTarget&, const CalibrationTarget&) = default;
};
[[nodiscard]] bool valid_calibration_target(const CalibrationTarget&) noexcept;
// The target's points in the plane (mm), in the order a detection reports them.
[[nodiscard]] std::vector<Point> calibration_target_layout(const CalibrationTarget&);

// Detection of one frame.
enum class CalibrationRejection : std::uint8_t { none, not_found, blurred, inconsistent };
struct CalibrationFrameDetection final {
  CalibrationRejection rejection{CalibrationRejection::not_found};
  std::vector<Point> points;  // layout order (empty unless accepted)
  double sharpness{};         // edge width in source px (lower is sharper)
};
// A frame whose edges are wider than this many source px is rejected (corners shift under blur), and so
// is a frame whose edge width cannot be measured (too little contrast, circles too small to profile).
inline constexpr double kCalibrationSharpnessLimit = 3.5;
// Whether detected points are a plausible, correctly ordered view of the layout: every local
// neighbourhood agrees with an affine map of the layout (a mis-ordered or swapped point does not)
// and every local triangle keeps the orientation of a front view (no fold, no mirrored order).
[[nodiscard]] bool calibration_points_consistent(const CalibrationTarget&, std::span<const Point> points) noexcept;
// Checkerboards and symmetric grids are symmetric under a mirror of their point set: a detector order
// that reads the board mirrored is turned into the front-view order (rows reversed). False when the
// order cannot be a front view (an asymmetric grid read mirrored).
bool calibration_front_order(const CalibrationTarget&, std::vector<Point>& points) noexcept;

struct CalibrationDetection final {
  std::uint32_t frame{};       // the clip's frame index
  double seconds{};            // its source time (the decoded frame's start)
  std::vector<Point> points;   // layout order
  double sharpness{};
};
// The detection pass over a clip: accepted frames and why the others were rejected.
struct CalibrationScan final {
  std::uint32_t width{}, height{};        // the oriented source frame
  CalibrationTarget target;
  std::vector<CalibrationDetection> detections; // by frame
  std::size_t examined{}, not_found{}, blurred{}, inconsistent{};
  [[nodiscard]] std::size_t bytes() const noexcept;
};

// Frame selection (spec 11.4: coverage): automatic picks a well-spread subset by image position,
// scale and tilt; the user can force a frame in, out or into the held-out set.
enum class CalibrationFrameUse : std::uint8_t { automatic, include, exclude, hold_out };
enum class CalibrationFrameRole : std::uint8_t { unused, calibrate, held_out };
inline constexpr std::size_t kCalibrationAutoFrames = 30;   // automatic calibration frames
inline constexpr std::size_t kCalibrationMaxFrames = 60;    // calibration frames, forced ones included
inline constexpr std::size_t kCalibrationMinFrames = 4;     // fewer cannot calibrate
// The pose-independent view descriptor: the points' centre (frame fractions), their scale (sqrt of
// the covered fraction of the frame) and the foreshortening along each target axis (log ratios of
// opposite outer edges: a tilt proxy).
struct CalibrationView final { double x{}, y{}, scale{}, tilt_x{}, tilt_y{}; };
[[nodiscard]] CalibrationView calibration_view(const CalibrationTarget&, std::span<const Point> points, double width, double height) noexcept;
// One role per detection. Forced uses win; automatic fills up to kCalibrationAutoFrames calibration
// frames by coverage gain and view distance, then holds out about 15 % more (at least 2 when there
// are enough frames), chosen among the remaining frames as the views least like the calibration set.
[[nodiscard]] std::vector<CalibrationFrameRole> select_calibration_frames(const CalibrationScan&, std::span<const CalibrationFrameUse> uses);

// Coverage map: target points of the calibration frames per image cell, and the radial reach
// (spec 11.4 observability: a term the coverage cannot support stays locked).
struct CalibrationCoverage final {
  std::uint32_t columns{}, rows{};      // cells across / down the frame
  std::vector<std::uint32_t> cells;     // row-major point counts
  std::size_t points{}, frames{};
  double reach{};                       // the largest point radius / the frame corner's radius (from the centre)
  std::array<double, 4> quadrant_reach{}; // per quadrant (top-left, top-right, bottom-left, bottom-right)
  std::size_t outer_points{};           // points beyond 0.6 of the corner radius
  [[nodiscard]] double covered() const noexcept; // fraction of cells with a point
};
[[nodiscard]] CalibrationCoverage calibration_coverage(const CalibrationScan&, std::span<const CalibrationFrameRole>,
                                                       CalibrationFrameRole which = CalibrationFrameRole::calibrate);

// The calibration (the adapter's fit; spec 11.4): Brown–Conrady k1..k3, p1/p2 and the principal point,
// or a native fisheye projection with the same terms. Focal length is always estimated. Terms are
// released in order (k1, k2, principal point, tangential, k3) only when the coverage supports them
// and the data determines them: the released distortion terms jointly move no point of the frame's
// edge by more than kCalibrationDistortionLimitPx (1 sigma, focal length and centre marginalised) and
// the principal point is known within kCalibrationCenterLimitPx (twice those for a term 3 sigma from
// zero, which locking would bias by more); otherwise they stay locked (0, or the frame centre) and say why.
enum class CalibrationTerm : std::uint8_t { focal, k1, k2, principal_point, tangential, k3 };
inline constexpr std::array<std::string_view, 6> kCalibrationTermLabels{"Focal Length", "K1", "K2", "Principal Point", "P1, P2", "K3"};
enum class CalibrationTermState : std::uint8_t { released, locked_user, locked_coverage, locked_ambiguous, locked_domain };
struct CalibrationLocks final {
  bool principal_point{}, k2{}, k3{}, tangential{};
  friend bool operator==(const CalibrationLocks&, const CalibrationLocks&) = default;
};
inline constexpr double kCalibrationDistortionLimitPx = 1; // released distortion: 1-sigma displacement anywhere on the frame edge
inline constexpr double kCalibrationCenterLimitPx = 2;      // released principal point: 1 sigma per axis
inline constexpr double kCalibrationFocalLimit = .01;     // focal 1-sigma / focal above which the result is Ambiguous
inline constexpr double kCalibrationNoiseFloorPx = .1;    // the measurement noise assumed at least (detections are never exact)
inline constexpr double kCalibrationPoorFitPx = 1.5;      // a calibration RMS above this is not a usable fit
inline constexpr double kCalibrationTiltMinDegrees = 10;  // tilt needed (about two axes) to separate focal length from distance
// What the coverage can support, per CalibrationTerm: empty when supported, else why not (spec 11.4).
// k1 needs the target a third of the way to the frame corners; k2 and the tangential terms the outer
// part of the frame; the principal point every quadrant; k3 the frame corners.
[[nodiscard]] std::array<std::string, 6> calibration_coverage_support(const CalibrationCoverage&);
struct CalibrationProblem final {
  std::uint32_t width{}, height{};
  CalibrationTarget target;
  LensModelKind model{LensModelKind::brown_conrady};
  CalibrationLocks locks;
  std::vector<CalibrationDetection> calibrate, held_out;
};
enum class CalibrationOutcome : std::uint8_t { calibrated, ambiguous, failed };
inline constexpr std::array<std::string_view, 3> kCalibrationOutcomeLabels{"Calibrated", "Ambiguous", "Failed"};
struct CalibrationTermReport final {
  CalibrationTermState state{CalibrationTermState::locked_coverage};
  double sigma_px{};   // released: its own 1-sigma effect at the frame corner, px (focal: sigma of the focal length, px)
  std::string reason;  // why a term is locked
};
struct CalibrationFrameFit final {
  std::uint32_t frame{};
  bool held_out{};
  double rms{};         // px
  double tilt{};        // degrees between the target's normal and the optical axis
  double distance{};    // mm (target spacing units) to the target's centre
};
struct CalibrationResidual final {
  Point position;       // the detected point
  Point error;          // detected - reprojected, px
  std::uint32_t frame{};
  bool held_out{};
  bool outlier{};       // left out of the final fit (kCalibrationOutlierSigma)
};
// After the staged fit, observations whose residual exceeds this many robust sigmas (the median residual
// length / 1.1774, at least kCalibrationNoiseFloorPx) are left out and the lens is adjusted once more.
inline constexpr double kCalibrationOutlierSigma = 4;
struct CalibrationResult final {
  CalibrationOutcome outcome{CalibrationOutcome::failed};
  std::string message;                // why Ambiguous / Failed, or what was locked
  TrackingLens lens;                  // known when calibrated (focal, centre, model and the released terms)
  std::array<CalibrationTermReport, 6> terms{};
  double rms{};                       // all calibration observations, px
  std::optional<double> held_out_rms; // the held-out frames re-posed with the calibrated lens fixed
  std::size_t observations{}, held_out_observations{};
  std::size_t held_out_frames{};                       // held-out frames given
  std::vector<std::uint32_t> held_out_failed;          // held-out frames that could not be posed under the lens
  std::size_t outliers{};                              // observations left out of the final fit
  double outlier_limit_px{};                           // their residual threshold
  double distortion_sigma_px{};       // the released distortion terms' joint 1-sigma displacement, largest on the frame edge
  double center_sigma_px{};           // the principal point's 1 sigma (largest axis; 0 when locked)
  double reach{};                     // the calibration frames' coverage reach (CalibrationCoverage::reach)
  std::vector<CalibrationFrameFit> frames;      // calibration frames, then held-out ones
  std::vector<CalibrationResidual> residuals;   // every observation
  double seconds{};
  std::string provenance;
};
[[nodiscard]] std::string calibration_result_text(const CalibrationResult&);
// Mean residual length per coverage cell (negative: no observation), row-major.
[[nodiscard]] std::vector<double> calibration_residual_map(const CalibrationResult&, std::uint32_t columns, std::uint32_t rows,
                                                           double width, double height, bool held_out = false);
// The coverage grid the maps use for a frame (about nine cells across the short side).
[[nodiscard]] std::array<std::uint32_t, 2> calibration_grid(double width, double height) noexcept;

// A calibrated lens on footage of another size: exact for a uniform resize (focal and centre scale,
// focal-normalised terms stay); none when the aspect differs by more than 0.2 % (another crop).
[[nodiscard]] std::optional<TrackingLens> tracking_lens_for_frame(const TrackingLens&, double from_width, double from_height,
                                                                  double to_width, double to_height) noexcept;
} // namespace vecto::core
