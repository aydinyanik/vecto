#include "lens_preview_binding.hpp"
#include "skottie_preview_canvas.hpp"
#include "renderer/skia_scene_draw_internal.hpp"

namespace vecto::ui::windows {
namespace {
class LensPreviewFrame final : public renderer::CanvasPreview {
 public:
  explicit LensPreviewFrame(const core::EvaluatedEffect& effect)
  {
    effect_.lens_scene = effect.lens_scene;
    effect_.lens_origin = effect.lens_origin;
    effect_.lens = effect.lens;
  }
  void draw(SkCanvas& canvas, std::uint32_t width, std::uint32_t height, double) const override {
    renderer::detail::draw_lens_aperture_preview(canvas,effect_,int(width),int(height));
  }
 private:
  core::EvaluatedEffect effect_;
};
} // namespace
void install_lens_preview() {
  lens_preview_factory() = [](QWidget* parent) {
    auto* canvas = new SkottiePreviewCanvas(parent);
    canvas->setObjectName("LensAperturePreview");
    canvas->setAccessibleName(QStringLiteral("Live Lens Blur aperture on black"));
    canvas->setMinimumSize(120, 120); canvas->setMaximumHeight(180);
    canvas->setContextMenuPolicy(Qt::PreventContextMenu);
    return LensPreviewBinding{canvas, [canvas](const core::EvaluatedEffect* effect) {
      if (effect) canvas->set_frame(std::make_shared<LensPreviewFrame>(*effect));
      else canvas->clear();
    }};
  };
}
} // namespace vecto::ui::windows
