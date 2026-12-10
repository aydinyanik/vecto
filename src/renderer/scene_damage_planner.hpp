#pragma once

#include "skia_scene_draw.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::renderer {

// What a presenter redraws in one retained working buffer. Pass it to
// draw_evaluated_scene through SceneDrawOverrides::damage.
struct SceneDamage final {
  bool full_redraw{true};
  bool skip{};  // the buffer already shows this scene; draw nothing
  bool resets_peers{};  // the other buffers lost track of the scene too
  // World units, rounded out to whole device pixels: the hard redraw clip.
  std::optional<core::Rect> region;
  // Every item intersecting `region`, in draw order.
  std::vector<std::size_t> items;
};

// Canvas overlay state that changes working-buffer pixels. Handles, guides and
// other editor decoration draw on the presented image, never into the buffer.
struct RetainedOverlayState final {
  bool present{};
  const void* preview{};
  const void* pixel_preview{};
  TransparencyBackground transparency_background{TransparencyBackground::white};
  CanvasBackgroundPalette background_palette;
  bool light_workspace_background{};
  bool pencil_cleanup_preview{};
  std::vector<core::Uuid> pencil_cleanup_originals;
  bool show_tile_repeats{};
  bool operator==(const RetainedOverlayState&) const = default;
};
[[nodiscard]] RetainedOverlayState retained_overlay_state(const CanvasOverlay* overlay);

// True when `scene.dirty_region` fully describes the change from the scene
// with generation `previous`: generations advance by one, the scene is not a
// full redraw, and nothing in it paints outside its item bounds.
[[nodiscard]] bool scene_damage_continues(const core::EvaluatedScene& scene,
                                          std::optional<std::uint64_t> previous);

// True when `scene` draws the picture of the scene with generation `previous`: it follows
// that scene and its damage is empty (an edit to objects nothing reads moved handles only).
// What its items paint outside their bounds does not matter then.
[[nodiscard]] bool scene_picture_unchanged(const core::EvaluatedScene& scene,
                                           std::optional<std::uint64_t> previous);

struct DamageView final {
  core::CanvasCamera camera;
  double logical_width{};
  double logical_height{};
  double device_scale{1.0};
};

// Plans partial redraws for one or more retained working buffers (one on
// Linux, one per flip-chain buffer on Windows). A scene's dirty region is
// relative to the scene published just before it, so damage is trusted only
// when generations advance by one; anything else redraws every buffer fully.
// Items are redrawn only where they intersect the damage, under a hard pixel
// clip. The evaluator already widens each scene's damage over effects and
// backdrop readers that overlap it (their visual and sampling bounds), so a
// union of per-scene damage stays closed over them.
class SceneDamagePlanner final {
 public:
  void reset(std::size_t buffer_count);
  // Every buffer needs a full redraw, for example after a playback-cache image
  // was presented instead of drawing the working buffer.
  void invalidate() noexcept;
  void damage(core::Rect);
  // `reset` carries presenter-side reasons that make all retained pixels stale:
  // view or extent changes, provisional stages, pending refinement.
  [[nodiscard]] SceneDamage plan(std::size_t buffer, const core::EvaluatedScene& scene,
                                 const CanvasOverlay* overlay, const DamageView& view,
                                 bool reset) const;
  // Record that `buffer` now shows `scene` as drawn with `damage`.
  void drawn(std::size_t buffer, const core::EvaluatedScene& scene,
             const CanvasOverlay* overlay, const SceneDamage& damage);

 private:
  struct Buffer final {
    bool valid{};
    std::optional<core::Rect> pending;  // scene changes since this buffer was drawn
    RetainedOverlayState overlay;
  };
  std::vector<Buffer> buffers_;
  std::optional<std::uint64_t> generation_;  // newest scene drawn into any buffer
  // Its paint identity: a camera reprojection or filtered copy keeps the generation.
  std::shared_ptr<const std::uint8_t> identity_;
  [[nodiscard]] bool shows(const core::EvaluatedScene& scene) const noexcept {
    return generation_ && scene.generation == *generation_ && scene.paint_identity == identity_;
  }
};

}  // namespace vecto::renderer
