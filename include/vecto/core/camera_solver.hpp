#pragma once
// Application boundary of the camera solver (TRACK-003; motion-tracking.md 11.3-11.5). The optional
// analysis adapter (src/motion_analysis, OpenCV + Ceres + Eigen, all private) installs the
// implementation; without it Camera Track is unavailable with a reason. Frames are indices into the
// caller's solved range; positions are raw (distorted) source pixels, pixel centres at +0.5.
#include "vecto/core/camera_solve.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
struct CameraSolveTrack final {
  Uuid id;
  bool manual{}; // a manual track: weighted higher (kCameraSolveManualWeight)
  struct Observation final { std::uint32_t frame{}; Point position; };
  std::vector<Observation> observations; // frames strictly increasing
};
inline constexpr double kCameraSolveManualWeight = 4;
// Refine (spec 11.3, 11.5): the accepted solution in problem terms, the start of a Refine solve. Its
// gauge camera stays fixed (and another camera's baseline length), so the solved world and the
// scene frame placing it in the artboard stay valid; its released lens parameters stay released.
struct CameraSolveWarmStart final {
  TrackingLens lens;                       // the accepted calibration
  bool focal_released{}, k1_released{}, k2_released{};
  bool rotation_only{};                    // the accepted result is a rotation-only camera (directions)
  CameraSolveMode mode{CameraSolveMode::automatic}; // the accepted solve's mode (Auto or Rotation Only; Refine keeps it)
  double parallax{};                       // the accepted diagnosis' parallax, degrees (reported; Refine diagnoses anew)
  std::int32_t reference{-1};              // frame index of the accepted gauge camera (-1: outside this range)
  struct Pose final {
    std::uint32_t frame{};
    std::array<double, 4> rotation{1, 0, 0, 0}; // world -> camera (w, x, y, z)
    std::array<double, 3> center{};
  };
  std::vector<Pose> poses;                 // accepted cameras on the problem's frames, by frame
  std::vector<std::optional<std::array<double, 3>>> points; // per problem track: its landmark (or direction)
};
struct CameraSolveProblem final {
  std::uint32_t width{}, height{};
  std::uint32_t frames{};          // frame indices 0 .. frames - 1
  std::vector<CameraSolveTrack> tracks;
  CameraSolveSettings settings;
  // The tracker's Known lens: used as given (nothing about the lens is estimated). Otherwise the
  // focal length is estimated under `focal_prior` (px; none: a broad field-of-view prior) with the
  // principal point at `center` (none: the image centre) locked.
  TrackingLens known;
  std::optional<double> focal_prior;
  double focal_prior_sigma{.05};    // relative (log-normal) uncertainty of focal_prior
  std::optional<Point> center;
  std::optional<CameraSolveWarmStart> warm; // Refine: the accepted solution (required by the refine mode)
};
// The pre-solve consensus check ("find erratic"): robust frame-pair geometry over the automatic
// tracks; flags tracks that disagree with the scene's rigid motion. Nondestructive: callers keep the
// samples and exclude erratic tracks from the solve.
struct CameraSolveConsensus final {
  std::vector<bool> erratic;  // per problem track
  std::size_t pairs{};        // frame pairs tested
};
struct CameraSolveStage final {
  std::string label;  // "Diagnosing", "Initialising", "Registering 120/300", "Refining"
  double fraction{};  // 0..1 of the solve
};
// Solved poses for every frame index (none: not solved) plus the snapshot fields the solver owns
// (outcome, lens, cameras without pts, tracks in problem order, diagnostics, message). The caller
// fills pts, track ids, revision, inputs and the scene frame.
struct CameraSolveResult final {
  CameraSolve solve;
  std::vector<std::int32_t> camera_of_frame;  // per frame index: index into solve.cameras, -1 none
  std::uint32_t reference_frame{};            // the gauge camera's frame index
};
class CameraSolver {
 public:
  virtual ~CameraSolver() = default;
  // `lanes`: pool lanes the solve may use for independent work (focal candidates, registration, the
  // lens jackknife), each bundle adjustment single-threaded on one of them; the all-frame refinement
  // leases its extra Ceres threads from the shared CPU budget (PlaybackCache::reserve_cpus).
  virtual void set_lanes(unsigned) {}
  [[nodiscard]] virtual CameraSolveConsensus consensus(const CameraSolveProblem&, std::stop_token) = 0;
  // Throws on cancellation (stop requested) or an internal failure; otherwise every outcome is a result.
  [[nodiscard]] virtual CameraSolveResult solve(const CameraSolveProblem&, std::stop_token,
                                                const std::function<void(const CameraSolveStage&)>& progress) = 0;
  [[nodiscard]] virtual std::string provenance() const = 0;
};
using CameraSolverFactory = std::function<std::unique_ptr<CameraSolver>()>;
void install_camera_solver(CameraSolverFactory);
// Null when no solver is installed (the adapter is optional).
[[nodiscard]] std::unique_ptr<CameraSolver> make_camera_solver();
[[nodiscard]] bool camera_solver_available();
} // namespace vecto::core
