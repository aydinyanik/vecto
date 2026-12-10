#pragma once

#include <array>
#include <string_view>

namespace vecto::core {
// Derived, read-only Object Properties / Read Result sockets. Local means the graph owner's
// full input frame, not the referenced object's parent or its placement frame.
inline constexpr std::array<std::string_view, 3> kGraphWorldPose{
    "pose.world.x", "pose.world.y", "pose.world.direction"};
inline constexpr std::array<std::string_view, 3> kGraphOwnerLocalPose{
    "pose.owner_local.x", "pose.owner_local.y", "pose.owner_local.direction"};
[[nodiscard]] constexpr bool graph_pose_socket(std::string_view socket) noexcept {
  for (const auto id : kGraphWorldPose) if (id == socket) return true;
  for (const auto id : kGraphOwnerLocalPose) if (id == socket) return true;
  return false;
}
} // namespace vecto::core
