#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
struct PlaybackScene final {
  EvaluatedScene scene;
  std::optional<EvaluationWarning> warning;
  bool interaction_only{};
  // The authored mutation revision (and evaluator history restore epoch) whose handles and
  // artboard labels the scene carries. Later unrendered edits (unrendered_objects.hpp) keep the
  // frame; restoring refreshes them.
  std::uint64_t revision{}, epoch{};
  // The frame's sampled document, kept only for a scene with 3D Layers: the viewport's
  // layer renderer gathers the layer's solids and cameras from it when the cache fill
  // draws this frame. Shared with the frame's copies; an interaction-only frame drops it.
  std::shared_ptr<const Document> sampled{};
};
[[nodiscard]] std::vector<PlaybackAllocation> playback_scene_allocations(const PlaybackScene&);
[[nodiscard]] std::uint64_t playback_scene_size(const PlaybackScene&);
[[nodiscard]] std::uint64_t playback_scene_size(const EvaluatedScene&);
[[nodiscard]] std::uint64_t playback_scene_copy_size(const EvaluatedScene&);
// One walk for both: playback_scene_copy_size and the ledger of a retained `scene`.
struct PlaybackSceneCopyCosts final {
  std::uint64_t copy_bytes{};
  std::vector<PlaybackAllocation> allocations;
};
[[nodiscard]] PlaybackSceneCopyCosts playback_scene_copy_costs(const EvaluatedScene& scene);
// Full-frame retention keeps the geometry/proxies required by picking and live
// handles. Raster-only programs and image payloads are not a second scene cache.
void compact_playback_interaction(PlaybackScene&);
}
