#pragma once

#include "../geometry/point_math.hpp"
#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace vecto::core::fit_detail {
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::cross;
using geometry::point_math::length;
using geometry::point_math::lerp;
using Cubic = std::array<Point,4>;
inline constexpr unsigned correction_spans=4;

struct SurfaceSample { Point point,du,dv; };
// Tensor-product Bernstein patches. Adjacent patches share boundary values and
// first derivatives; they are not an evaluated triangle mesh.
struct SurfacePatch final {
  double u0{},u1{1},v0{},v1{1};
  unsigned degree{3};
  Point origin;
  // Position controls are relative to a shared boundary origin. Derivative nets
  // use the columns derivative_tangent and its counterclockwise normal; their
  // parameters remain global u/v. Sampling and certification share these nets.
  std::vector<Point> controls;
  Point derivative_tangent{1,0};
  std::array<Point,30> du_controls{},dv_controls{};
  unsigned smooth_corners{};
  // Called once before publication, only for a genuinely shared boundary
  // tangent. Corner jets are its signed source-side parameter speeds.
  void set_corner_frame(unsigned corner,Point tangent,double u_speed,double v_speed) noexcept;
  // World position with derivatives in the stored frame, before its world
  // transform. This avoids losing small normal components in a round trip.
  [[nodiscard]] SurfaceSample sample_in_frame(double u,double v) const noexcept;
  [[nodiscard]] SurfaceSample sample(double u,double v) const noexcept;
};
struct SurfaceOffset final {
  std::array<Point,16> controls{};
  std::array<Point,12> du_controls{},dv_controls{};
};
// Supplemental actual-negative reserve witnesses in the originating patch's
// global UV coordinates. Local L-infinity distance <=1/8 merges nearby probes;
// the deepest violation and violation-weighted spread are retained, deepest first.
// Collection is passive; optional output is reset on each certificate call.
struct MarginWitnesses final {
  std::array<Point,4> points{};
  std::size_t count{};
};
[[nodiscard]] Cubic cubic_interval(Cubic curve,double start,double end) noexcept;
// Restricts a tensor polynomial with degrees at most three in each axis. Derivative
// nets are restricted as values; their global parameter units do not change.
void restrict_surface(std::span<const Point> controls,unsigned degree_u,unsigned degree_v,
    double u0,double u1,double v0,double v1,std::span<Point> result) noexcept;
// Certifies the Jacobian's sign using its Bernstein coefficients, subdividing
// uncertain intervals. Zero is permitted on the boundary (e.g. a circle corner),
// never a reversed interior. An inconclusive certificate rejects the map.
[[nodiscard]] bool orientation_preserving(const SurfacePatch& patch,Point* witness=nullptr);
// Requires orientation_preserving, then certifies det(DF_world)/target_scale^2
// >= margin*(min(u,1-u)+min(v,1-v)). Each patch lies within one half per axis.
// work_used counts margin-proof cells, bounded by min(max_work,16384). A zero
// allowance rejects before either proof. The sign proof retains its separate
// budget. Failure returns a global-UV witness.
[[nodiscard]] bool has_orientation_margin(const SurfacePatch& patch,double target_scale,double margin,
    Point* witness=nullptr,std::size_t* work_used=nullptr,std::size_t max_work=16384,MarginWitnesses* witnesses=nullptr);
// A patch-local bicubic displacement multiplied by the global zero-boundary bubble.
[[nodiscard]] SurfacePatch offset_surface(const SurfacePatch& patch,const SurfaceOffset& offset);
struct Envelope;
[[nodiscard]] bool optimize_envelope(const Envelope& envelope,const std::array<double,16>& preservation,
    std::vector<SurfacePatch>& output);
} // namespace vecto::core::fit_detail
