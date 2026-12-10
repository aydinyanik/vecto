#pragma once
#include "vecto/core/evaluator.hpp"
#include <vector>

namespace vecto::application {
struct OutputSnapshot;
namespace lottie_detail {
struct Planner;
// Independent vector frames, held over [begin,end) source-frame intervals.
// No correspondence or interpolation is invented across a contour change.
struct PathFrame {
  double begin{},end{};
  std::vector<core::DrawItem> items;
};
struct FramePaths {
  std::vector<PathFrame> frames;
  core::Rect bounds;
};
void request_frame_paths(Planner&,const core::Uuid&);
bool frame_path_owner(const Planner&,const core::Uuid&);
void prepare_simulation_paths(Planner&);
void prepare_modifier_paths(Planner&);
std::vector<core::Uuid> modifier_frame_fallbacks(const Planner&);
void convert_frame_paths(Planner&,const OutputSnapshot&,core::EvaluatedScene&);
} // namespace lottie_detail
} // namespace vecto::application
