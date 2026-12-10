#pragma once
// Curve Follow: artwork bent along one Bone route's centerline (GAME-014; docs/plans/
// game-character-runtime/solver-extraction.md, blocker B9). Shared by Vecto's Rig Binding
// (src/modifiers/rig_binding_map.cpp) and the game runtime (runtime/core), so both run the
// same functions.
//
// Floating point: Vecto compiled this math for x86-64-v3 with contraction on, which fused
// a few expressions into multiply-adds; they are written out with std::fma here, so the
// solver's contraction-off build keeps Vecto's bits and gives the same bits under every
// compiler. std::hypot, std::pow, std::cos and std::sin stay library calls, as in Vecto.

#include "vecto/core/value_types.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace vecto::core {

// A Bone route's centerline: straight pieces joined by quadratic joint curves
// whose extent comes from each joint's sharpness and bias. Rest and posed spines
// share one layout, so the bind pose maps to itself.
struct RigSpine final {
  std::vector<Point> joints;      // pivots, then the last tip
  std::vector<double> before, after;  // per joint: curve extent along the incoming/outgoing bone
  std::vector<double> start;      // per bone: polyline length before it (rest parameter)
};

// One Bone of the route at rest, in the binding space: pivot, axis angle (radians), length.
struct RigCurveBone final {
  Point origin{};
  double angle{};
  double length{};
};

// One Bone's joint and width settings: the joint at its base (sharpness 0 Smooth to 1
// Defined, bias -1 toward the parent to 1 toward this Bone) and its width response.
struct RigCurveJoint final {
  double sharpness{0.5};
  double bias{0};
  double preserve_area{0};
  double max_width_change{1};
};

// The evaluated Curve Follow of one binding at one pose.
struct RigCurveFollow final {
  RigSpine rest, posed;
  std::vector<double> width;  // per bone: transverse response for its relative stretch
  double total{};             // rest polyline length
  double start_width{1}, end_width{1}, influence{1};
};

enum class RigCurveProblem { none, route_changed, zero_length };

// Transverse factor for a length factor `lambda`: lambda^-preserve_area, bounded by
// 1 + max_width_change and its inverse; 1 when lambda is not positive.
[[nodiscard]] double rig_width_response(double lambda, double preserve_area, double max_width_change) noexcept;

// Builds `out` for the route at rest (`rest`, one entry per Bone) posed at `posed` (the
// Bones' pivots, then the last tip: one more entry than `rest`). Reuses `out`'s storage, so
// building the same route again does not allocate.
RigCurveProblem build_rig_curve_follow(std::span<const RigCurveBone> rest, std::span<const Point> posed,
                                       std::span<const RigCurveJoint> joints, double start_width, double end_width,
                                       double influence, RigCurveFollow& out);

// Maps a rest point of the binding space to where the posed route shows it.
[[nodiscard]] Point map_rig_curve_follow(Point point, const RigCurveFollow& follow) noexcept;

// GAME-061 hand-off: the mapping in two steps. Where a rest point sits on the rest spine (its
// piece, parameter and signed offset) depends on the rest spine only, which no pose changes, so
// a caller may locate each point once and map it every pose:
// map_rig_curve_follow(p, f) == map_located_rig_curve_follow(p, locate_rig_curve_follow(p, f), f)
// bit for bit, for any `f` built from the same rest Bones and joint settings.
struct RigCurvePoint final {
  std::size_t index{};
  bool joint{};
  double parameter{}, offset{};
};
[[nodiscard]] RigCurvePoint locate_rig_curve_follow(Point point, const RigCurveFollow& follow) noexcept;
[[nodiscard]] Point map_located_rig_curve_follow(Point point, const RigCurvePoint& at,
                                                 const RigCurveFollow& follow) noexcept;

}  // namespace vecto::core
