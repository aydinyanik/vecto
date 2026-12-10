#include "graph_modeling_velocity.hpp"

#include "graph_modeling_geometry.hpp"
#include "node_graph_motion.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <cmath>
#include <memory>

namespace vecto::core {
namespace {

// Owner-local velocity as an affine function of the owner-local position.
struct LocalVelocity final {
  Point at_origin, per_x, per_y;
  bool valid{};
};

Point velocity_at(const LocalVelocity& motion, Point position) {
  return {
      motion.at_origin.x + motion.per_x.x * position.x + motion.per_y.x * position.y,
      motion.at_origin.y + motion.per_x.y * position.x + motion.per_y.y * position.y,
  };
}

GraphValue velocity_output(const LocalVelocity& motion, Point position, std::string_view output) {
  if (output == "valid") return motion.valid;
  const auto velocity = motion.valid ? velocity_at(motion, position) : Point{};
  if (output == "velocity") return velocity;
  const double speed = std::hypot(velocity.x, velocity.y);
  if (output == "speed") return speed;
  // Direction: a unit vector, or zero when the position is not moving.
  if (!(speed > 1e-12)) return Point{};
  return Point{velocity.x / speed, velocity.y / speed};
}

}  // namespace

void append_graph_velocity_motion(const ObjectMotion& motion, std::vector<GraphValue>& args) {
  LocalVelocity local;
  // World velocity of the material point at local p is rate(p). Turning it back by the
  // linear part of the world transform expresses it in the owner's own axes.
  auto linear = motion.world;
  linear.tx = 0;
  linear.ty = 0;
  const auto to_local = inverse(linear);
  if (object_motion_valid(motion) && to_local) {
    const auto local_velocity = [&](Point position) {
      return transform_point(*to_local, transform_point(motion.rate, position));
    };
    local.at_origin = local_velocity({0, 0});
    const auto along_x = local_velocity({1, 0});
    const auto along_y = local_velocity({0, 1});
    local.per_x = {along_x.x - local.at_origin.x, along_x.y - local.at_origin.y};
    local.per_y = {along_y.x - local.at_origin.x, along_y.y - local.at_origin.y};
    local.valid = std::isfinite(local.at_origin.x) && std::isfinite(local.at_origin.y) &&
        std::isfinite(local.per_x.x) && std::isfinite(local.per_x.y) &&
        std::isfinite(local.per_y.x) && std::isfinite(local.per_y.y);
    if (!local.valid) local = {};
  }
  args.emplace_back(local.at_origin);
  args.emplace_back(local.per_x);
  args.emplace_back(local.per_y);
  args.emplace_back(local.valid);
}

bool append_graph_velocity_motion(const Document& authored, const Uuid& owner, double frame,
    std::vector<GraphValue>& args, std::string& error) {
  const auto motion = graph_object_motion(authored, owner, frame, error);
  if (!motion) return false;
  append_graph_velocity_motion(*motion, args);
  return true;
}

std::optional<GraphValue> evaluate_graph_velocity(const std::vector<GraphValue>& args, std::string_view socket,
    std::string& error) {
  if (args.size() != 1 + kGraphVelocityMotionArguments) {
    error = "Velocity needs its owner's motion, which is unavailable here.";
    return {};
  }
  const auto* at_origin = std::get_if<Point>(&args[1]);
  const auto* per_x = std::get_if<Point>(&args[2]);
  const auto* per_y = std::get_if<Point>(&args[3]);
  const auto* valid = std::get_if<bool>(&args[4]);
  if (!at_origin || !per_x || !per_y || !valid) {
    error = "Velocity needs its owner's motion, which is unavailable here.";
    return {};
  }
  const LocalVelocity motion{*at_origin, *per_x, *per_y, *valid};
  const auto output = std::string(socket);

  const auto* expression = std::get_if<GraphElementFieldPtr>(&args[0]);
  if (!expression || !*expression) {
    const auto* position = std::get_if<Point>(&args[0]);
    if (!position || !graph_valid_position(*position, error)) {
      if (error.empty()) error = "Velocity Position must be a Vec2D.";
      return {};
    }
    return velocity_output(motion, *position, output);
  }

  // A per-element Position: answer per element too.
  if ((*expression)->depth >= 64 || (*expression)->work >= kGraphLoopWork) {
    error = "Sampling expression exceeds its budget.";
    return {};
  }
  auto field = std::make_shared<GraphElementField>();
  field->type = output == "valid" ? GraphSocketType::boolean :
      output == "speed" ? GraphSocketType::number : GraphSocketType::vector2;
  field->depth = (*expression)->depth + 1;
  field->work = (*expression)->work + 1;
  field->sample = [motion, output, input = args[0]](const GraphElementContext& context,
      std::string& error) -> std::optional<GraphValue> {
    const auto sampled = sample_graph_element(input, context, error);
    if (!sampled) return {};
    const auto* position = std::get_if<Point>(&*sampled);
    if (!position) {
      error = "Velocity Position must be a Vec2D.";
      return {};
    }
    if (!graph_valid_position(*position, error)) return {};
    return velocity_output(motion, *position, output);
  };
  return GraphElementFieldPtr{field};
}

}  // namespace vecto::core
