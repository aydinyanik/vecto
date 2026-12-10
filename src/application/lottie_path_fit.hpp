#pragma once
#include "lottie_internal.hpp"
#include "../evaluation/coherent_path_fit.hpp"

namespace vecto::application::lottie_detail {
using core::CoherentFitBudget;
using core::DeformerLink;
using core::DeformerSampler;
using core::PathFit;
using core::ShapeContour;
using core::ShapeCubic;
using core::ShapeKey;
using core::ShapeScheduleChanged;
using core::ShapeSpan;
using core::TemporalFit;
// Unreduced comparison key: exact per-contour serialized value sizes only.
struct BaselineKey {double frame{};std::vector<std::size_t> sizes;bool hold{};};
std::vector<std::size_t> shape_value_sizes(const PathFit&,const std::vector<ShapeCubic>&);
ShapeData shape_animation(Planner&,const PathFit&,const std::vector<ShapeKey>&,
    const std::vector<BaselineKey>&);
} // namespace vecto::application::lottie_detail
