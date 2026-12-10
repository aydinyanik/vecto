#pragma once
// Published object motion (docs/features/object-field.md "Published object motion"):
// evaluated data an object carries next to its world transform at one time. It is
// never authored, keyed or serialized.
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>

namespace vecto::core {

enum class ObjectMotionStatus : std::uint8_t {
  valid,
  // The pose jumped inside the probe window (Step key, Switch, teleport): consumers
  // treat the object as not moving rather than reading a huge velocity.
  discontinuous,
};

struct ObjectMotion final {
  AffineTransform world;         // W(t), document world space
  AffineTransform rate{0, 0, 0, 0, 0, 0};          // dW/dt per second, componentwise
  AffineTransform acceleration{0, 0, 0, 0, 0, 0};  // d²W/dt² per second²
  Point origin{};                // transform origin, object-local; W(origin) is the pivot
  double rotation{};             // degrees, from W
  double angular_velocity{};     // degrees/second, unwrapped
  double angular_acceleration{}; // degrees/second²
  Point scale{1.0, 1.0}, scale_rate{};
  ObjectMotionStatus status{ObjectMotionStatus::valid};
  // Keys and parents alone explain the pose; otherwise a graph write, Layout, constraint,
  // simulation or Alembic reference moves it, and re-sampling tracks would miss that.
  bool keyed{true};
  friend bool operator==(const ObjectMotion&, const ObjectMotion&) = default;
};

// Probes are centred on t: half a timeline frame either side, and an eighth of a frame
// either side for the discontinuity check. Velocity uses the one-frame window.
inline constexpr double kMotionProbeFrames = 0.5;
inline constexpr double kMotionInnerProbeFrames = 0.125;
inline constexpr std::array<double, 4> kMotionProbeOffsets{
    -kMotionProbeFrames, -kMotionInnerProbeFrames, kMotionInnerProbeFrames, kMotionProbeFrames};

// World transforms at t + kMotionProbeOffsets (frames) and at t; `seconds_per_frame`
// converts frame offsets to seconds.
struct ObjectMotionProbes final {
  std::array<AffineTransform, 4> around;
  AffineTransform world;
  Point origin{};
  double seconds_per_frame{1.0 / 24.0};
};

[[nodiscard]] ObjectMotion object_motion_from_probes(const ObjectMotionProbes& probes) noexcept;
// A record for an object that does not move at all.
[[nodiscard]] ObjectMotion stationary_object_motion(AffineTransform world, Point origin) noexcept;
[[nodiscard]] bool object_motion_valid(const ObjectMotion& motion) noexcept;

[[nodiscard]] Point motion_pivot(const ObjectMotion& motion) noexcept;
// Velocity/acceleration of the material point now at world `point` (units/s, units/s²);
// zero for a discontinuous or singular record.
[[nodiscard]] Point motion_velocity_at(const ObjectMotion& motion, Point point) noexcept;
[[nodiscard]] Point motion_acceleration_at(const ObjectMotion& motion, Point point) noexcept;
[[nodiscard]] Point motion_pivot_velocity(const ObjectMotion& motion) noexcept;
[[nodiscard]] Point motion_pivot_acceleration(const ObjectMotion& motion) noexcept;
// The pose `seconds` after the record's time, integrating pivot velocity and
// acceleration, angular velocity/acceleration about the pivot and local scale rate.
// Exact for constant rates; used where exact re-sampling is unavailable (Motion Blur).
[[nodiscard]] AffineTransform extrapolate_object_motion(const ObjectMotion& motion, double seconds) noexcept;

}  // namespace vecto::core
