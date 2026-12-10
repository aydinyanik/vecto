#pragma once


#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include "vecto/core/document_primitives.hpp"

namespace vecto::geometry {

// Raw pointer samples are transient tool input. They are deliberately separate
// from PathIntent so a dense device polyline can never become document state.
struct PencilSample final {
  core::Point position{};  // frozen gesture-start screen space
  double pressure{1.0};
  bool pressure_available{};
  double tilt_x{}, tilt_y{}, velocity{}, timestamp{};
  double roll{};  // barrel roll, [-1, 1) of a half turn
  friend bool operator==(const PencilSample&, const PencilSample&) = default;
};

struct FittedPencilCubic final {
  core::Point start{};
  core::Point control1{};
  core::Point control2{};
  core::Point end{};
  std::size_t first_sample{};
  std::size_t last_sample{};
  friend bool operator==(const FittedPencilCubic&,
                         const FittedPencilCubic&) = default;
};

struct PencilFitResult final {
  std::vector<FittedPencilCubic> cubics;
  std::vector<core::PathPressureKnot> pressure;
  std::size_t accepted_samples{};
  bool pressure_available{};
  double maximum_error_pixels{};
  std::string error;
  [[nodiscard]] explicit operator bool() const noexcept {
    return error.empty() && !cubics.empty();
  }
};

// One least-squares candidate, without recursive splitting or pressure work.
// Parameters stay ordered during geometric reparameterization. Callers decide
// whether the candidate meets their local error/topology constraints.
// Endpoint tangents point forwards at the start and backwards at the end.
struct PencilCubicCandidate final {
  FittedPencilCubic cubic;
  std::vector<double> parameters;
};
[[nodiscard]] std::optional<PencilCubicCandidate> fit_pencil_cubic_candidate(
    std::span<const PencilSample> samples,
    std::array<core::Point, 2> endpoint_tangents,
    std::span<const double> weights = {});

[[nodiscard]] double pencil_fit_error_pixels(double smoothing) noexcept;
[[nodiscard]] double pencil_cleanup_error_pixels(double cleanup) noexcept;

// Deterministic chord-length cubic fitting. Consecutive duplicate positions
// are discarded before fitting, pressure is clamped, and no input sample is
// retained in the result.
[[nodiscard]] PencilFitResult fit_pencil_stroke(
    const std::vector<PencilSample>& samples, double smoothing,
    bool closed);

// Destructive cleanup is an explicit command, so it uses a wider tolerance
// than live Pencil fitting and is never applied until the user presses Apply.
[[nodiscard]] PencilFitResult fit_pencil_cleanup(
    const std::vector<PencilSample>& samples, double cleanup,
    bool closed);
[[nodiscard]] PencilFitResult fit_pencil_cleanup_with_error(
    const std::vector<PencilSample>& samples, double maximum_error_pixels,
    bool closed);

}  // namespace vecto::geometry
