#pragma once

#include "fit_curve_surface.hpp"
#include <memory>
#include <optional>
#include <string>

namespace vecto::core::fit_detail {
struct BoundarySpan final {
  double start{},end{};
  Cubic curve,local_curve;
  // Derivatives in the span's enclosing normalized parameter, before rounding
  // positions back into modifier-local/world coordinates.
  std::array<Point,3> derivatives{};
};
// One positive-winding, periodic approximation in normalized arc-length space.
// Published preparations are immutable and independent of the source cage/Offset.
struct PreparedBoundary final {
  std::shared_ptr<const CanonicalPath> boundary;
  double tolerance{},smoothing{};
  std::vector<BoundarySpan> spans;
  Point origin;
  double top_phase{},scale{},area{};
  std::optional<std::string> warning;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
struct Envelope final {
  Rect cage;
  double offset{},tolerance{},smoothing{};
  std::shared_ptr<const CanonicalPath> boundary;
  std::shared_ptr<const PreparedBoundary> prepared;
  std::array<double,4> cuts{};
  std::array<std::vector<BoundarySpan>,4> sides;
  std::vector<double> u_knots,v_knots;
  std::vector<SurfacePatch> patches;
  std::optional<std::string> warning;
  [[nodiscard]] std::size_t patch_at(double u,double v) const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
[[nodiscard]] std::shared_ptr<const Envelope> make_envelope(std::shared_ptr<const CanonicalPath> boundary,
    Rect cage,double offset,double tolerance,double smoothing,std::shared_ptr<const PreparedBoundary> prepared = {});
} // namespace vecto::core::fit_detail
