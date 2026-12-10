#pragma once
#include "renderer/skia_layer_3d_draw.hpp"
#include "vecto/core/catcher_outline.hpp"

#include <memory>
#include <span>
#include <vector>

class GrRecordingContext;
namespace vecto::solid {
struct CatcherShadowSet;
}
namespace vecto::renderer::gltf {
// UI-owned shadow images of a layer's shadow catchers in the Filament preview
// (solids-3d.md, "Shadow catchers in the Filament preview"). Each catcher's CPU maps
// (solid/render/catcher_shadow_source.hpp) are uploaded and resolved by one SkSL pass
// into a catcher-space image of the shadow amount: sky occlusion of the height field,
// the catcher's AO and each area light's soft projected shadow. Images depend on the
// sources only: orbiting reuses them and only places them on new quads.
class CatcherShadowImages final {
 public:
  // Rebuilds the images when `sources` is not the set of the previous call.
  void update(std::shared_ptr<const solid::CatcherShadowSet> sources, GrRecordingContext*);
  // The images on their catchers' projected quads (core::catcher_outlines under the
  // camera the body is rendered with). A catcher without an outline is left out.
  [[nodiscard]] std::vector<Layer3DCatcherShadow> place(std::span<const core::CatcherOutline>) const;

 private:
  std::shared_ptr<const solid::CatcherShadowSet> sources_;
  std::vector<sk_sp<SkImage>> images_;
};
}  // namespace vecto::renderer::gltf
