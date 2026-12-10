#pragma once

#include "fit_curve_surface.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace vecto::core::fit_detail::optimization {
inline constexpr unsigned width=correction_spans+3,count=width*width,dofs=2*count;
inline constexpr double regularization=.002,clearance=.02,initial_penalty=8;
using Coefficients=std::array<Point,count>;
using Matrix=std::array<std::array<double,dofs>,dofs>;
using Vector=std::array<double,dofs>;
struct Sample final {
  Point du,dv,position,frame{1,0};
  Point affine_gradient{};
  std::array<double,count> u{},v{};
  std::array<unsigned,16> indices{};
  unsigned size{};
  unsigned affine_axis{};
  double affine_intercept{};
  double radius{},minimum{},denominator{},weight{},multiplier{};
};
struct Problem final {
  std::vector<Sample> orientation,shape;
  Matrix fixed_hessian{};
  // Derivatives use physical source coordinates and one area-anchored scale.
  double sx{},sy{},penalty{initial_penalty},clearance{},tolerance{};
  mutable std::size_t merit_iterates{},merit_trials{};
  mutable double merit_ms{};
};
using WidePoint=std::array<long double,2>;
using WideJets=std::array<long double,8>;
struct MeritCache final {
  std::array<WidePoint,count> current{};
  std::vector<WideJets> orientation,shape;
  bool identity_inputs{};
};
void prepare_merit(const Problem& problem,const Coefficients& current,MeritCache& cache);
long double energy_change(const Problem& problem,const Coefficients& current,const Coefficients& next,
                          const MeritCache* cache=nullptr);
} // namespace vecto::core::fit_detail::optimization
