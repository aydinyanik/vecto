#pragma once
// 3D Layer bodies for playback cache frames (Full Frames). The cache fill draws frames other
// than the presented one; a body belongs to its sampled frame, so the fill asks the viewport's
// repeatable layer renderer (Layer3DDrawProvider::repeatable) for the bodies of each frame.
#include <cstdint>
#include <memory>
#include <optional>

namespace vecto::core {
struct CanvasProjection;
struct EvaluatedScene;
struct PlaybackFrameKey;
struct PlaybackScene;
}
namespace vecto::renderer {
struct Layer3DDrawProvider;
struct PlaybackOutputTarget;

enum class PlaybackLayerBodyState : std::uint8_t {
  ready,    // `provider` holds the settled bodies of the frame
  pending,  // still rendering or simulating: ask again on a later idle tick
  failed,   // this frame cannot get its bodies
};

// Implemented by the canvas (ui/windows/playback_layer_fill). UI thread only.
class PlaybackLayerBodies {
 public:
  virtual ~PlaybackLayerBodies() = default;
  // The bodies of `scene`'s 3D Layers, for the canvas view or for `output`'s board on its
  // output pixel grid. Never waits for the GPU, the layer renderer or a particle simulation:
  // unfinished work reports `pending` and continues between calls. `provider` is valid until
  // the next call or the next event-loop pass, whichever comes first.
  [[nodiscard]] virtual PlaybackLayerBodyState prepare(const core::PlaybackFrameKey& frame,
      const std::shared_ptr<const core::PlaybackScene>& scene, const PlaybackOutputTarget* output,
      Layer3DDrawProvider& provider) = 0;
};

// The projection a display-only output frame of `target`'s board is drawn with: `target.scale`
// pixels per board unit, the corner of the board rectangle at pixel (0, 0). Empty when `scene`
// lacks the board.
[[nodiscard]] std::optional<core::CanvasProjection> playback_output_projection(
    const core::EvaluatedScene& scene, const PlaybackOutputTarget& target);
}  // namespace vecto::renderer
