#pragma once

#include "vecto/core/document_materials.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
struct CanonicalPath;
enum class EvaluationQuality : std::uint8_t;
}

namespace vecto::geometry {

struct ArcLengthTolerance final {
  double absolute{};
  double relative{};
  double inverse_parameter{};
  friend bool operator==(const ArcLengthTolerance&,
                         const ArcLengthTolerance&) = default;
};

enum class ArcLengthSegmentKind : std::uint8_t { line, cubic };

// A canonical segment and its accepted adaptive length leaves. Control points
// are owner-local evaluated geometry, never authoritative document state.
struct ArcLengthLeaf final {
  double t0{};
  double t1{1.0};
  double length{};
  double cumulative{};
  double allocated_error{};
  std::uint8_t depth{};
  std::array<core::Point, 4> cubic{};
  friend bool operator==(const ArcLengthLeaf&, const ArcLengthLeaf&) = default;
};

struct ArcLengthSegment final {
  ArcLengthSegmentKind kind{ArcLengthSegmentKind::line};
  std::array<core::Point, 4> cubic{};
  double length{};
  double cumulative{};
  std::vector<ArcLengthLeaf> leaves;
  friend bool operator==(const ArcLengthSegment&, const ArcLengthSegment&) = default;
};

struct ArcLengthContour final {
  std::vector<ArcLengthSegment> segments;
  double length{};
  bool closed{};
  bool approximate{};
  core::Uuid source_contour;
  friend bool operator==(const ArcLengthContour&, const ArcLengthContour&) = default;
};

struct ArcLengthTable final {
  std::vector<ArcLengthContour> contours;
  ArcLengthTolerance tolerance;
  core::EvaluationQuality quality;
  std::size_t evaluated_segments{};
  std::size_t accepted_leaves{};
  bool approximate{};
  friend bool operator==(const ArcLengthTable&, const ArcLengthTable&) = default;
};

struct PathCoordinate final {
  std::size_t contour{};
  std::size_t segment{};
  double parameter{};
  double normalized_length{};
  core::Point point{};
  bool degenerate{};
  friend bool operator==(const PathCoordinate&, const PathCoordinate&) = default;
};

using PremultipliedLinearRgba = core::LinearRgba;

[[nodiscard]] ArcLengthTolerance arc_length_tolerance(
    core::EvaluationQuality quality) noexcept;
[[nodiscard]] ArcLengthTable build_arc_length_table(
    const core::CanonicalPath& path, core::EvaluationQuality quality);
[[nodiscard]] PathCoordinate path_coordinate_at(
    const ArcLengthTable& table, std::size_t contour, double normalized_length) noexcept;
[[nodiscard]] core::Point path_tangent_at(
    const ArcLengthTable& table, std::size_t contour,
    double normalized_length) noexcept;
// Reuse a resolved coordinate when sampling both position and tangent.
[[nodiscard]] core::Point path_tangent_at(
    const ArcLengthTable& table, const PathCoordinate& coordinate) noexcept;
[[nodiscard]] double normalized_length_at_parameter(
    const ArcLengthTable& table, std::size_t contour, std::size_t segment,
    double parameter) noexcept;
// Returns an exact line/cubic subpath for an interval in one contour. Interval
// endpoints come from inverse arc-length lookup; renderer flattening is not an
// input to this operation.
[[nodiscard]] core::CanonicalPath path_interval(
    const ArcLengthTable& table, std::size_t contour,
    double normalized_start, double normalized_end);

[[nodiscard]] PremultipliedLinearRgba to_premultiplied_linear(
    core::Color color) noexcept;
[[nodiscard]] PremultipliedLinearRgba sample_path_gradient(
    const core::PathLengthMaterialIntent& material, double normalized_length) noexcept;
// Stops sorted once for repeated sampling of one material. Borrows the
// material; it must outlive the prepared gradient and stay unmodified.
struct PreparedPathGradient final {
  const core::PathLengthMaterialIntent* material = nullptr;
  std::vector<const core::GradientStop*> stops;
};
[[nodiscard]] PreparedPathGradient prepare_path_gradient(
    const core::PathLengthMaterialIntent& material);
[[nodiscard]] PremultipliedLinearRgba sample_path_gradient(
    const PreparedPathGradient& gradient, double normalized_length) noexcept;
// Normalized lengths in [0, 1] where a stop or a ramp-window seam lands, for
// exact hard edges; empty when the window repeats too densely to list.
[[nodiscard]] std::vector<double> path_gradient_stop_coordinates(
    const core::PathLengthMaterialIntent& material);
[[nodiscard]] core::Color to_document_color(
    PremultipliedLinearRgba color) noexcept;

class ArcLengthTableCache final {
 public:
  explicit ArcLengthTableCache(std::size_t maximum_entries = 128) noexcept;
  ~ArcLengthTableCache();
  ArcLengthTableCache(const ArcLengthTableCache&) = delete;
  ArcLengthTableCache& operator=(const ArcLengthTableCache&) = delete;
  [[nodiscard]] std::shared_ptr<const ArcLengthTable> get(
      const std::shared_ptr<const core::CanonicalPath>& path,
      core::EvaluationQuality quality, bool* cache_hit = nullptr);
  void prune() noexcept;
  void clear() noexcept;
  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] std::uint64_t builds() const noexcept;

 private:
  struct Entry;
  std::vector<Entry> entries_;
  std::size_t maximum_entries_{};
  std::uint64_t sequence_{};
  std::uint64_t builds_{};
};

}  // namespace vecto::geometry
