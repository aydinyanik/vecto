#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>
namespace vecto::core {
namespace { std::mutex mutex; MotionAnalyzerFactory factory; }
std::shared_ptr<const AnalysisLuma> analysis_luma(const ImagePixels& image) noexcept {
  const auto* carrier = dynamic_cast<const AnalysisLumaCarrier*>(image.external.get());
  auto luma = carrier ? carrier->analysis_luma() : nullptr;
  if (!luma || luma->width != image.width || luma->height != image.height ||
      luma->bytes.size() != std::size_t(image.width) * image.height) return {};
  return luma;
}
AnalysisRegion tracking_default_region(unsigned width, unsigned height) {
  // Calibrated on real 1080p clips: a 29 px pattern (radius 14) and a 72 px
  // per-frame search at 1920x1080, scaled with the source's linear size.
  const double size = std::sqrt(double(width) * double(height));
  const double pattern = std::clamp(std::round(.0095 * size), 6., 64.);
  const double search = std::clamp(std::max(3 * pattern, std::round(.05 * size)), pattern, 2048.);
  return {{pattern, pattern}, {search, search}, false};
}
AnalysisRegion tracking_default_region(unsigned width, unsigned height, Point position) {
  auto region = tracking_default_region(width, height);
  // The pattern must start inside the source frame.
  const double edge = std::floor(std::min({position.x, position.y, width - position.x, height - position.y})) - 1;
  const double pattern = std::clamp(std::min(region.pattern.x, edge), 2., 128.);
  const double search = std::max(region.search.x, pattern);
  return {{pattern, pattern}, {search, search}, false};
}
AnalysisRegion MotionAnalyzer::suggest_region(const ImagePixels& image, Point position) const {
  return tracking_default_region(image.width, image.height, position);
}
std::vector<AnalysisKeyframeResult> MotionAnalyzer::keyframes(const ImagePixels&, std::span<const AnalysisPoint> points) {
  return std::vector<AnalysisKeyframeResult>(points.size());
}
std::vector<AnalysisMatch> MotionAnalyzer::reacquire(const ImagePixels&, std::span<const AnalysisReacquire> requests, std::stop_token,
    std::shared_ptr<AnalysisFrameFeatures>*) {
  std::vector<AnalysisMatch> result(requests.size());
  for (std::size_t i = 0; i < requests.size(); ++i) result[i].position = requests[i].predicted;
  return result;
}
MotionAnalyzer::TrackAndReacquire MotionAnalyzer::track_and_reacquire(const ImagePixels& first, const ImagePixels& second,
    std::span<const AnalysisPoint> points, std::span<const AnalysisReacquire> requests, std::stop_token stop) {
  TrackAndReacquire result;
  if (!points.empty()) result.tracked = track(first, second, points, stop);
  if (!requests.empty() && !stop.stop_requested()) result.reacquired = reacquire(second, requests, stop);
  return result;
}
std::shared_ptr<const AnalysisSurfaceState> MotionAnalyzer::surface_key(const ImagePixels&, const AnalysisSurfaceKey&) { return {}; }
std::shared_ptr<const AnalysisSurfaceState> MotionAnalyzer::surface_resume(const std::shared_ptr<const AnalysisSurfaceState>&,
    const SurfaceQuad&, const ImagePixels&) { return {}; }
std::shared_ptr<const AnalysisSurfaceState> MotionAnalyzer::surface_hold(const std::shared_ptr<const AnalysisSurfaceState>& state,
    const ImagePixels&) { return state; }
std::vector<AnalysisSurfaceMatch> MotionAnalyzer::track_surfaces(const ImagePixels&, const ImagePixels&,
    std::span<const AnalysisSurfaceStep> steps, std::stop_token) {
  std::vector<AnalysisSurfaceMatch> result(steps.size());
  for (auto& match : result) match.loss = AnalysisLoss::unreliable;
  return result;
}
void install_motion_analyzer(MotionAnalyzerFactory value) { std::lock_guard lock(mutex); factory = std::move(value); }
bool motion_analysis_available() { std::lock_guard lock(mutex); return bool(factory); }
std::unique_ptr<MotionAnalyzer> make_motion_analyzer() {
  MotionAnalyzerFactory copy;
  { std::lock_guard lock(mutex); copy = factory; }
  if (!copy) throw std::runtime_error("Motion analysis unavailable: provision the optional OpenCV SDK and rebuild");
  return copy();
}
namespace { std::mutex solver_mutex; CameraSolverFactory solver_factory; }
void install_camera_solver(CameraSolverFactory value) { std::lock_guard lock(solver_mutex); solver_factory = std::move(value); }
bool camera_solver_available() { std::lock_guard lock(solver_mutex); return bool(solver_factory); }
std::unique_ptr<CameraSolver> make_camera_solver() {
  CameraSolverFactory copy;
  { std::lock_guard lock(solver_mutex); copy = solver_factory; }
  return copy ? copy() : nullptr;
}
} // namespace vecto::core
