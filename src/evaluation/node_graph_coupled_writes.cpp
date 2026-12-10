#include "vecto/core/node_graph_coupled_writes.hpp"

#include "vecto/core/corner_pin.hpp"
#include "vecto/core/solved_camera.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace vecto::core {
namespace {
constexpr std::string_view kEffectPrefix = "effect.";
constexpr std::string_view kCornerPin = ".corner_pin.";
constexpr std::string_view kEnvelopePrefix = "envelope.";
constexpr std::string_view kPathPointPrefix = "path.point.";
constexpr std::string_view kCameraPose = "camera.pose.";
}  // namespace

std::optional<std::string_view> graph_coupled_group(std::string_view property, bool camera) noexcept {
  // A camera's pose and intrinsics: one group per owner.
  if (camera && std::ranges::any_of(kSolvedCameraProperties, [&](std::string_view name) { return name == property; })) return kCameraPose;
  // An Envelope's mode and corners, and a path's points: one group per owner (the key is the prefix).
  for (const auto prefix : {kEnvelopePrefix, kPathPointPrefix})
    if (property.starts_with(prefix)) return prefix;
  // effect.<effect id>.corner_pin.<member>: the group key is everything before <member>.
  if (!property.starts_with(kEffectPrefix)) return std::nullopt;
  const auto at = property.find(kCornerPin, kEffectPrefix.size());
  if (at == std::string_view::npos) return std::nullopt;
  const auto member = property.substr(at + 1);
  // The mode, the eight coordinates and the lens describe one placement together (Strength is independent).
  const bool coupled = member == kCornerPinCoordinateMode ||
      std::ranges::any_of(std::span(corner_pin_property_names).first(8), [&](std::string_view name) { return name == member; }) ||
      std::ranges::any_of(corner_pin_lens_property_names, [&](std::string_view name) { return name == member; });
  if (!coupled) return std::nullopt;
  return property.substr(0, at + kCornerPin.size());
}

void drop_coupled_graph_writes(std::vector<AnimationSample>& writes, const std::vector<GraphFailedWrite>& failed,
                               const std::function<bool(const Uuid&)>& camera) {
  if (failed.empty() || writes.empty()) return;
  const auto is_camera = [&](const Uuid& owner) { return camera && camera(owner); };
  std::vector<std::pair<Uuid, std::string_view>> groups;
  for (const auto& write : failed)
    for (const std::string_view property : {std::string_view(write.first), std::string_view(write.second)})
      if (const auto group = property.empty() ? std::nullopt : graph_coupled_group(property, is_camera(write.owner)))
        groups.emplace_back(write.owner, *group);
  if (groups.empty()) return;
  std::erase_if(writes, [&](const AnimationSample& write) {
    const auto group = graph_coupled_group(write.property, is_camera(write.owner));
    return group && std::ranges::any_of(groups, [&](const auto& g) { return g.first == write.owner && g.second == *group; });
  });
}
}  // namespace vecto::core
