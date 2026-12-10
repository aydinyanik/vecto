#pragma once

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "vecto/core/evaluator.hpp"

#include <cstdint>
#include <memory>
#include <optional>

class GrDirectContext;
class SkCanvas;
class SkSurface;

namespace vecto::renderer {

struct CanvasOverlay;

// A picture of the whole document at 100% (smaller for documents beyond 4096 px), shown under a
// stand-in wherever the last sharp picture has nothing: the rest of a long pan, the surround of
// a zoom-out. Rendered in the background while the view rests, again after the document's
// content changed. Until then the previous one stays; a document with 3D Layers, particles or
// a running Live simulation has none.
class NavigationBaseLevel final {
 public:
  NavigationBaseLevel();
  ~NavigationBaseLevel();
  NavigationBaseLevel(const NavigationBaseLevel&) = delete;
  NavigationBaseLevel& operator=(const NavigationBaseLevel&) = delete;

  // The scene's content changed (an edit, another frame): the picture is out of date.
  void content_changed() noexcept;
  void reset() noexcept;
  // Renders one step on `context` (the surfaces match `working`). True while steps remain or
  // the last one is still on the GPU: call again on a later idle pass.
  [[nodiscard]] bool service(GrDirectContext& context, SkSurface& working, const core::EvaluatedScene& scene,
                             const CanvasOverlay* overlay);
  // `canvas` is in document units.
  void draw(SkCanvas& canvas) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// The last sharp canvas picture, shown moved to the current view while a pan or zoom still
// renders the effect rasters of its real frame (see EffectRenderBudget). It is the whole
// composited picture, so the real frame replaces it as a whole.
class NavigationStandIn final {
 public:
  // An unrotated canvas view and the pixels of the working image that show it.
  struct View final {
    core::CanvasCamera camera{};
    double logical_width{};
    double logical_height{};
    double device_scale{1.0};
    std::uint32_t pixel_width{};
    std::uint32_t pixel_height{};

    [[nodiscard]] bool same_as(const View& other) const noexcept {
      return !(camera.pan != other.camera.pan) && camera.zoom == other.camera.zoom &&
          camera.fit_width == other.camera.fit_width && camera.fit_height == other.camera.fit_height &&
          logical_width == other.logical_width && logical_height == other.logical_height &&
          device_scale == other.device_scale && pixel_width == other.pixel_width &&
          pixel_height == other.pixel_height;
    }
  };

  [[nodiscard]] bool pending() const noexcept { return bool(picture_); }
  // `picture` shows the scene at `view`. Kept until the real frame of a later view is there.
  void keep(sk_sp<SkImage> picture, const View& view);
  void clear() noexcept;
  // Another document: nothing kept for the previous one applies.
  void reset() noexcept;
  [[nodiscard]] NavigationBaseLevel& base() noexcept { return base_; }

  // Fills `working` with the canvas background and artboard pages of `view`, the base level
  // over them and the kept picture where it reaches. The same scale and a whole-pixel offset copy it exactly.
  void draw(SkCanvas& working, const core::EvaluatedScene& scene, const CanvasOverlay* overlay,
            const View& view) const;

 private:
  sk_sp<SkImage> picture_;
  View view_{};
  NavigationBaseLevel base_;
};

}  // namespace vecto::renderer
