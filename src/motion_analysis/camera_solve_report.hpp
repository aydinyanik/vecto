#pragma once
// Results, diagnostics and the honest outcome of a camera solve (TRACK-003; motion-tracking.md 11.4,
// 11.5, 12.4): the snapshot fields the solver owns from a finished reconstruction, shared by the Auto,
// Rotation-only and Refine paths.
#include "camera_solve_lens.hpp"
#include "camera_solve_model.hpp"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace vecto::motion_analysis {
inline std::string solve_fixed(double value, int digits) { char t[48]; std::snprintf(t, sizeof t, "%.*f", digits, value); return t; }
inline double solve_percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0;
  const auto at = v.begin() + std::ptrdiff_t(std::min(v.size() - 1, std::size_t(p * double(v.size() - 1) + .5)));
  std::nth_element(v.begin(), at, v.end());
  return *at;
}
// What the pipeline leaves for the report: its reconstruction state and decisions.
struct SolveReport final {
  const core::CameraSolveProblem& problem;
  const SolveData& data;
  const Reconstruction& rec;
  const core::CameraSolveConsensus& consensus;
  const LensPlan& plan;
  const LensDecision& lens_decision;
  const std::vector<std::uint32_t>& keyframes;
  double parallax{};
  std::size_t readmitted{};
  bool solved{}, trace{};
  core::CameraSolveOutcome outcome{core::CameraSolveOutcome::camera_and_depth};
  std::string message;
};
// Fills `result` (cameras, tracks, diagnostics, lens, outcome and message; spec 11.5) and runs the
// rolling-shutter / stabilization check (spec 12.4) on a published result.
void report_solve(core::CameraSolveResult& result, SolveReport report);
} // namespace vecto::motion_analysis
