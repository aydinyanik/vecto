#include "node_graph_motion.hpp"

#include "object_motion_resolver.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/physics_family.hpp"

#include <cmath>

namespace vecto::core {
namespace {

bool moved_after_graphs(const Document& document, const Uuid& target) {
  std::optional<Uuid> cursor = target;
  for (std::size_t depth = 0; cursor && depth < 4096; ++depth, cursor = document.parent_of(*cursor)) {
    if (document.physics.rigid_body(*cursor)) return true;
    if (const auto* stack = document.object_constraints.find(*cursor); stack && !stack->tags.empty()) return true;
  }
  return false;
}

}  // namespace

std::optional<ObjectMotion> graph_object_motion(const Document& authored, const Uuid& target,
                                                std::optional<double> frame, std::string& error) {
  std::optional<ObjectMotion> motion;
  if (!frame) {
    if (const auto world = authored.world_matrix(target)) {
      const auto* transform = authored.transform_of(target);
      motion = stationary_object_motion(*world, transform ? transform->origin : Point{});
    }
  } else {
    if (moved_after_graphs(authored, target)) {
      error = "Motion of physics- or constraint-driven objects is unavailable in graphs; graphs run before them.";
      return std::nullopt;
    }
    motion = animated_object_motion(authored, target, *frame);
  }
  if (!motion) error = "Motion is unavailable: the object has no world transform.";
  return motion;
}

std::optional<GraphValue> graph_motion_value(const Document& authored, const Uuid& target, std::string_view socket,
                                             std::optional<double> frame, std::string& error) {
  const auto motion = graph_object_motion(authored, target, frame, error);
  if (!motion) return std::nullopt;
  const auto velocity = motion_pivot_velocity(*motion);
  if (socket == kGraphMotionVelocity) return GraphValue{velocity};
  if (socket == kGraphMotionSpeed) return GraphValue{std::hypot(velocity.x, velocity.y)};
  if (socket == kGraphMotionAcceleration) return GraphValue{motion_pivot_acceleration(*motion)};
  if (socket == kGraphMotionAngularVelocity)
    return GraphValue{object_motion_valid(*motion) ? motion->angular_velocity : 0.0};
  if (socket == kGraphMotionScaleRate)
    return GraphValue{object_motion_valid(*motion) ? motion->scale_rate : Point{}};
  error = "Motion output socket is unavailable.";
  return std::nullopt;
}

}  // namespace vecto::core
