// GAME-022: Path Follow on a path attachment (runtime/spec/format.md, section "Controls, poses
// and paths"). The path is a polyline in its node's frame with each point's normalized arc
// length and unit tangent, sampled by the exporter from Vecto's own arc-length table; the
// placement follows Vecto's curve_pose (src/evaluation/object_constraint_kinds.cpp) with the
// identity stretch of a path that does not deform.

#include "vecto_runtime/controls.hpp"

#include "vecto_runtime/character.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto_runtime {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kRadians = std::numbers::pi / 180.0;

// The point and tangent at normalized length `u` (0 to 1), in the path node's frame.
void sample_path(const Character& character, const PathRecord& path, double u, rig::Vec2& point,
                 rig::Vec2& tangent) noexcept {
  std::uint32_t low = 0;
  std::uint32_t high = path.point_count - 1;
  while (high - low > 1) {
    const std::uint32_t middle = low + (high - low) / 2;
    if (static_cast<double>(character.path_point(path.first_point + middle).length) <= u) {
      low = middle;
    } else {
      high = middle;
    }
  }
  const PathPointRecord a = character.path_point(path.first_point + low);
  const PathPointRecord b = character.path_point(path.first_point + high);
  const double span = static_cast<double>(b.length) - a.length;
  const double f = span > 0 ? std::clamp((u - a.length) / span, 0.0, 1.0) : 0.0;
  point = {a.x + (static_cast<double>(b.x) - a.x) * f, a.y + (static_cast<double>(b.y) - a.y) * f};
  tangent = {a.tangent_x + (static_cast<double>(b.tangent_x) - a.tangent_x) * f,
             a.tangent_y + (static_cast<double>(b.tangent_y) - a.tangent_y) * f};
  if (std::hypot(tangent.x, tangent.y) <= 1e-12) {
    tangent = {a.tangent_x, a.tangent_y};
  }
}

}  // namespace

bool path_follow_pose(const Character& character, const ConstraintRecord& record, std::uint32_t follow,
                      const rig::Frame& path_frame, const rig::Pose& from, double progress, rig::Pose& to) noexcept {
  if (follow == kNone) {
    return false;
  }
  const PathFollowRecord binding = character.path_follow(follow);
  const ConstraintTargetRecord target = character.constraint_target(binding.constraint_target);
  const PathRecord path = character.path(character.attachment(binding.attachment).data);
  const double u = path.closed != 0 ? progress - std::floor(progress) : std::clamp(progress, 0.0, 1.0);
  rig::Vec2 local{};
  rig::Vec2 along_local{};
  sample_path(character, path, u, local, along_local);
  const rig::Vec2 point = rig::transform_point(path_frame, local);
  const double tangent_x = path_frame.a * along_local.x + path_frame.c * along_local.y;
  const double tangent_y = path_frame.b * along_local.x + path_frame.d * along_local.y;
  const double angle = std::atan2(tangent_y, tangent_x) * kDegrees;

  const bool align = record.params[path_follow_param::align] != 0;
  const bool stretch = record.params[path_follow_param::follow_stretch] != 0;
  const double c = std::cos(angle * kRadians);
  const double s = std::sin(angle * kRadians);
  const auto turned = [&](rig::Vec2 p, double sign) {
    return rig::Vec2{c * p.x - sign * s * p.y, sign * s * p.x + c * p.y};
  };
  const rig::Vec2 offset{target.offset_x, target.offset_y};
  to = from;
  if (align) {
    const rig::Vec2 moved = turned(offset, 1);
    to.position = {point.x + moved.x, point.y + moved.y};
    to.rotation = rig::axis_rotation(angle, static_cast<rig::Axis>(record.axis), from.scale.y < 0) +
                  target.offset_rotation;
  } else {
    // World-axis offsets; with Follow Stretch they go through the (identity) stretch frame.
    const rig::Vec2 moved = stretch ? turned(turned(offset, -1), 1) : offset;
    to.position = {point.x + moved.x, point.y + moved.y};
  }
  if (stretch) {
    const double a = (to.rotation - angle) * kRadians;
    to.scale.x *= std::hypot(std::cos(a), std::sin(a)) * target.offset_scale_x;
    to.scale.y *= std::hypot(-std::sin(a), std::cos(a)) * target.offset_scale_y;
  }
  return true;
}

}  // namespace vecto_runtime
