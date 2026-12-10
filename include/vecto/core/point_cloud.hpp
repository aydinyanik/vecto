#pragma once

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vecto::core {

enum class PointCloudBrushMode : std::uint8_t {
  place, spray, draw, grab, erase, relax, orient, value
};

struct PointCloudBrushSettings final {
  PointCloudBrushMode mode{PointCloudBrushMode::spray};
  double radius{24.0};
  double density{0.5};
  double spacing{12.0};
  double strength{1.0};
  double flow{1.0};
  double randomness{};
  double rotation{};
  double value{1.0};
  double value_randomness{};
  bool orient_to_stroke{};
  friend bool operator==(const PointCloudBrushSettings&,
                         const PointCloudBrushSettings&) = default;
};

using PointCloudIdFactory = std::function<Uuid(std::size_t accepted_index)>;

// Gesture-local evaluated acceleration data. It is disposable and never part
// of authoritative document state.
class PointCloudStrokeCache final {
 public:
  void reset(std::span<const PointCloudPoint> points, double cell_size);
  [[nodiscard]] bool any_near(Point point, double radius) const;
  [[nodiscard]] bool contains_identity(std::string_view id) const;
  void add(const PointCloudPoint& point);

 private:
  [[nodiscard]] std::int64_t cell(double coordinate) const noexcept;
  [[nodiscard]] static std::uint64_t key(std::int64_t x,
                                         std::int64_t y) noexcept;
  double cell_size_{1.0};
  std::unordered_map<std::uint64_t, std::vector<Point>> cells_;
  std::unordered_set<std::string> identities_;
};

[[nodiscard]] PointCloudBrushMode point_cloud_brush_mode_for_modifiers(
    PointCloudBrushMode mode, bool shift, bool control) noexcept;
[[nodiscard]] double point_cloud_radius_from_horizontal_drag(
    double start_radius, double screen_delta_x,
    double local_units_per_screen_pixel) noexcept;

// Applies one complete local-space stroke to an immutable gesture baseline.
// The caller owns preview/commit transactions and supplies stable IDs so
// repeated previews of the same gesture preserve point identity.
[[nodiscard]] std::optional<std::vector<PointCloudPoint>> apply_point_cloud_stroke(
    std::span<const PointCloudPoint> existing, std::span<const Point> stroke,
    const PointCloudBrushSettings& settings, std::int32_t seed,
    const PointCloudIdFactory& create_id);

// Consumes an interactive preview so unchanged point IDs are moved rather than
// heap-copied on every brush tick.
[[nodiscard]] std::optional<std::vector<PointCloudPoint>>
apply_point_cloud_stroke_owned(
    std::vector<PointCloudPoint> existing, std::span<const Point> stroke,
    const PointCloudBrushSettings& settings, std::int32_t seed,
    const PointCloudIdFactory& create_id,
    PointCloudStrokeCache* cache = nullptr);

}  // namespace vecto::core
