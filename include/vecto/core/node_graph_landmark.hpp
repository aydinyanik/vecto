#pragma once
// Landmark Sample (docs/features/motion-tracking.md 6.3, 6.5; TRACK-003 T3b): a graph query node
// reading one landmark of a Motion Tracker's accepted camera solve, in the tracker's aligned scene
// (camera_scene.hpp). Its reference names the tracker and its scope the track ("tracking.track.<id>."),
// exactly like a Track Sample's: a structural source that selection never retargets, renewed with
// copies. Outputs: Position X / Y / Z (Number) and Valid (Boolean). The mode is the Position's space:
// Destination Parent (where the graph owner's transform.position lives; its parents' 3-D placement
// with the transforms graph writes of the same pass give them) or Artboard. Its one input, Distance
// (Number, px), places a rotation-only solve's landmark (a direction) that far from the camera.
//
// No track picked yet: pending (Valid off, Position 0, no problem). Ordinary loss (Valid off, a
// finite Position: the graph owner's incoming position in Destination Parent, 0 in Artboard): no
// solve, an outcome without a published camera, a track that is not a landmark of the solve.
// Structural failures fail the node with a problem (dependent writes fail): a deleted track or
// tracker, a source that is not a Motion Tracker, a singular parent placement.
#include "vecto/core/document_primitives.hpp"
#include <array>
#include <string_view>
#include <vector>

namespace vecto::core {
struct GraphWriteProperty;
inline constexpr std::string_view kLandmarkSampleValid = "valid";
inline constexpr std::array<std::string_view, 3> kLandmarkSamplePosition{"position_x", "position_y", "position_z"};
[[nodiscard]] bool graph_is_landmark_sample(PropertyGraphNodeKind) noexcept;
[[nodiscard]] std::vector<GraphWriteProperty> graph_landmark_sample_outputs();
} // namespace vecto::core
