#pragma once
#include "vecto/core/layer_3d_scene.hpp"
#include "solid/render/render_identity.hpp"
#include "solid/render/render_budget.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "skia_scene_draw.hpp"
#include <cstdint>
#include <optional>
#include <span>

class SkCanvas;
namespace vecto::renderer {
// Only the layer provider and source suppression propagate into FX/mask draws.
class Layer3DDrawScope final {
 public:
  explicit Layer3DDrawScope(const SceneDrawOverrides*);
  ~Layer3DDrawScope();
  [[nodiscard]] const SceneDrawOverrides* overrides() const noexcept { return &effective_; }
 private:
  SceneDrawOverrides effective_;
  const SceneDrawOverrides* previous_{};
};
enum class Layer3DBodyState : std::uint8_t { ready, pending, retired, unsupported };
// A shadow catcher's shadow in the Filament preview (solids-3d.md, "Shadow catchers in
// the Filament preview"): premultiplied black at the shadow amount in catcher space,
// mapped onto the catcher's projected quad by `world_from_image` (a perspective map into
// the body's world coordinates).
struct Layer3DCatcherShadow final {
  sk_sp<SkImage> image;
  SkMatrix world_from_image;
  std::uint32_t participant{~0u};  // The catcher's PrimaryCompositionProgram participant.
  bool shadows_on_transparent{true};
};
// Draws `shadow` onto everything already on `canvas` (world coordinates). Darkening only
// keeps the destination's alpha (artwork behind the catcher); otherwise the shadow is
// SrcOver black, which also shades transparent areas.
void draw_layer_3d_catcher_shadow(SkCanvas&, const Layer3DCatcherShadow&, bool darken_only);
struct PreparedLayer3DBody final {
  core::Layer3DKey key;
  Layer3DBodyState state{Layer3DBodyState::pending};
  std::uint64_t generation{}, retirement{}, presentation_revision{};
  core::Rect world;
  sk_sp<SkImage> image;
  std::vector<core::SolidFrameOccurrence> represented_solids;
  std::vector<core::Layer3DParticipantId> participants;
  std::uint64_t session{}, film_epoch{};
  solid::FilmMapping mapping;
  solid::CompositionDependencies dependencies;
  std::shared_ptr<solid::RenderBudget::Reservation> reservation;
  // Drawn onto the destination before the body; the body already holds them over its
  // own artwork (Layer3DBodyBuilder::accept_raster_region).
  std::vector<Layer3DCatcherShadow> catcher_shadows;
};
struct Layer3DDrawProvider final {
  std::span<const PreparedLayer3DBody> bodies;
  std::uint64_t presentation_revision{};
  // The bodies' renderer builds the same body again for any frame (the Filament viewport
  // layer): the playback cache may fill frames with them. A path-traced body refines with
  // every sample batch and is never repeatable.
  bool repeatable{};
  // A renderer that reports which scene its bodies are complete for (the Filament viewport
  // layer). A scene drawn with bodies complete for another scene (another frame, or a
  // simulation from before an edit) shows them provisionally: never kept in a cache.
  bool reports_settlement{};
  std::optional<std::uint64_t> settled_scene{};
  [[nodiscard]] bool current_for(std::uint64_t scene_generation) const noexcept {
    return !reports_settlement || settled_scene==scene_generation;
  }
  [[nodiscard]] const PreparedLayer3DBody* find(const core::Layer3DKey&) const noexcept;
  [[nodiscard]] const PreparedLayer3DBody* find(const solid::LayerRenderKey&) const noexcept;
};
// Raw premultiplied F16 sampling preserves signed zero-alpha corrections. Catcher
// shadows first darken what lies beneath the body.
void draw_layer_3d_body(SkCanvas&, const PreparedLayer3DBody&);
[[nodiscard]] std::uint64_t layer_3d_presentation_identity(const Layer3DDrawProvider*) noexcept;
struct Layer3DPresentationStamp final {
  solid::LayerRenderKey key;
  std::uint64_t identity{};
  core::Rect bounds;
};
[[nodiscard]] std::vector<Layer3DPresentationStamp> layer_3d_presentation_stamps(
    const core::EvaluatedScene&,const Layer3DDrawProvider*);
[[nodiscard]] std::optional<core::Rect> layer_3d_presentation_damage(const core::EvaluatedScene&,
    std::span<const Layer3DPresentationStamp> before,std::span<const Layer3DPresentationStamp> after);
[[nodiscard]] std::vector<std::uint64_t> layer_3d_scope_identities(
    const core::EvaluatedScene&,const Layer3DDrawProvider*);
}
