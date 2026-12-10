// GAME-041: the Game Preview's renderer adapter (skia_game_character_preview.hpp). The game's picture
// is drawn as an engine draws the runtime's output, in sRGB: textured triangles per draw item, the
// tint modulating the atlas. The finished layer is converted once into Vecto's linear working
// surface, like the Skottie preview, and the result is converted to sRGB for display (CPU raster). Vecto's picture goes through the scene renderer itself
// (draw_evaluated_scene), placed in character space by the same view transform. No readback.
#include "skia_game_character_preview.hpp"

#include "skia_working_color.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkVertices.h"

#include <algorithm>
#include <cmath>

namespace vecto::renderer {

struct GameCharacterAtlasImages::Impl final {
  struct Image final {
    sk_sp<SkImage> image;
    float width{}, height{};
  };
  std::vector<Image> pages;
};

GameCharacterAtlasImages::GameCharacterAtlasImages(const std::vector<Page>& pages, bool premultiplied)
    : impl_(std::make_unique<Impl>()) {
  for (const auto& page : pages) {
    Impl::Image image;
    const auto bytes = std::size_t(page.width) * std::size_t(page.height) * 4;
    if (page.rgba8 && page.width > 0 && page.height > 0 && page.rgba8->size() >= bytes) {
      const auto info = SkImageInfo::Make(int(page.width), int(page.height), kRGBA_8888_SkColorType,
                                          premultiplied ? kPremul_SkAlphaType : kUnpremul_SkAlphaType);
      image.image = SkImages::RasterFromData(info, SkData::MakeWithCopy(page.rgba8->data(), bytes),
                                             std::size_t(page.width) * 4);
      image.width = float(page.width);
      image.height = float(page.height);
    }
    impl_->pages.push_back(std::move(image));
  }
}

GameCharacterAtlasImages::~GameCharacterAtlasImages() = default;

namespace {

SkColor srgb(core::Color color, double alpha = 1) {
  const auto channel = [](double value) { return static_cast<U8CPU>(std::lround(std::clamp(value, 0.0, 1.0) * 255)); };
  return SkColorSetARGB(channel(color.alpha * alpha), channel(color.red), channel(color.green), channel(color.blue));
}

SkBlendMode blend_of(std::uint32_t blend) {
  switch (blend) {  // vecto_runtime::BlendMode: normal, add, multiply, screen
    case 1: return SkBlendMode::kPlus;
    case 2: return SkBlendMode::kMultiply;
    case 3: return SkBlendMode::kScreen;
    default: return SkBlendMode::kSrcOver;
  }
}

}  // namespace

class GameCharacterPreviewFrame final {
 public:
  explicit GameCharacterPreviewFrame(const GameCharacterPreviewInput& input) : input_(input) {}

  void draw(SkCanvas& canvas, std::uint32_t width, std::uint32_t height, double device_scale) const {
    canvas.clear(sk_color(input_.workspace));
    const double scale = input_.scale * device_scale;
    const double ox = input_.offset.x * device_scale;
    const double oy = input_.offset.y * device_scale;
    // The game composites in sRGB; the layer converts once into the linear working surface.
    SkPaint to_working;
    to_working.setColorFilter(SkColorFilters::SRGBToLinearGamma());
    if (input_.show_vecto) {
      draw_vecto(canvas, width, height, device_scale);
    } else {
      canvas.saveLayer(nullptr, &to_working);
      canvas.save();
      canvas.translate(float(ox), float(oy));
      canvas.scale(float(scale), float(scale));
      draw_game(canvas);
      canvas.restore();
      if (input_.show_drift) draw_drift(canvas, scale, ox, oy, device_scale);
      canvas.restore();
    }
    if (input_.tag) {
      canvas.saveLayer(nullptr, &to_working);
      input_.tag->draw(canvas, float(10 * device_scale), float(8 * device_scale));
      canvas.restore();
    }
  }

 private:
  void draw_vecto(SkCanvas& canvas, std::uint32_t width, std::uint32_t height, double device_scale) const {
    if (!input_.vecto_scene) return;
    // The scene's own renderer, in character space: world -> character -> view pixels.
    const core::CanvasProjection projection{input_.scale, input_.offset, device_scale};
    SceneDrawOverrides overrides;
    overrides.full_redraw = true;
    overrides.artwork_from_world = input_.world_to_character;
    canvas.saveLayer(nullptr, nullptr);
    (void)draw_evaluated_scene(canvas, *input_.vecto_scene, width, height, {}, double(width) / device_scale,
                               double(height) / device_scale, device_scale, nullptr, nullptr, nullptr, false,
                               &projection, &overrides);
    canvas.restore();
  }

  void draw_game(SkCanvas& canvas) const {
    if (!input_.atlas) return;
    const auto& pages = input_.atlas->impl_->pages;
    const auto count = input_.vertices.size() / 8;
    std::vector<SkPoint> positions;
    std::vector<SkPoint> texels;
    std::vector<SkColor> colors;
    std::vector<std::uint16_t> indices;
    for (const auto& draw : input_.draws) {
      if (draw.page >= pages.size() || !pages[draw.page].image || draw.index_count == 0) continue;
      if (std::size_t(draw.first_index) + draw.index_count > input_.indices.size()) continue;
      const auto& page = pages[draw.page];
      // The draw's own vertex range, rebased (SkVertices takes 16-bit indices).
      std::uint32_t first = UINT32_MAX;
      std::uint32_t last = 0;
      for (std::uint32_t i = 0; i < draw.index_count; ++i) {
        const auto index = input_.indices[draw.first_index + i];
        first = std::min(first, index);
        last = std::max(last, index);
      }
      if (last >= count || last - first >= 65535) continue;
      positions.clear();
      texels.clear();
      colors.clear();
      indices.clear();
      for (auto v = first; v <= last; ++v) {
        const float* vertex = input_.vertices.data() + std::size_t(v) * 8;
        positions.push_back({vertex[0], vertex[1]});
        texels.push_back({vertex[2] * page.width, vertex[3] * page.height});
        colors.push_back(SkColorSetARGB(static_cast<U8CPU>(std::lround(std::clamp(vertex[7], 0.0F, 1.0F) * 255)),
                                        static_cast<U8CPU>(std::lround(std::clamp(vertex[4], 0.0F, 1.0F) * 255)),
                                        static_cast<U8CPU>(std::lround(std::clamp(vertex[5], 0.0F, 1.0F) * 255)),
                                        static_cast<U8CPU>(std::lround(std::clamp(vertex[6], 0.0F, 1.0F) * 255))));
      }
      for (std::uint32_t i = 0; i < draw.index_count; ++i)
        indices.push_back(static_cast<std::uint16_t>(input_.indices[draw.first_index + i] - first));
      const auto vertices = SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode, int(positions.size()),
                                                 positions.data(), texels.data(), colors.data(), int(indices.size()),
                                                 indices.data());
      SkPaint paint;
      paint.setAntiAlias(true);
      paint.setShader(page.image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                             SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone)));
      paint.setBlendMode(blend_of(draw.blend));
      canvas.drawVertices(vertices, SkBlendMode::kModulate, paint);
    }
  }

  // Heat: the theme's Accent, stronger as drift grows towards the Tolerance; above it a solid Accent
  // dot with a bright ring, and the worst one's number beside it.
  void draw_drift(SkCanvas& canvas, double scale, double ox, double oy, double device_scale) const {
    const auto count = std::min(input_.drift.size(), input_.vertices.size() / 8);
    const double tolerance = input_.tolerance > 0 ? input_.tolerance : 1;
    const auto at = [&](std::size_t v) {
      const float* vertex = input_.vertices.data() + v * 8;
      return SkPoint{float(vertex[0] * scale + ox), float(vertex[1] * scale + oy)};
    };
    SkPaint heat;
    heat.setAntiAlias(true);
    for (std::size_t v = 0; v < count; ++v) {
      const double drift = input_.drift[v];
      if (drift <= 0) continue;
      const double strength = std::min(drift / tolerance, 1.0);
      if (strength < 0.02) continue;
      heat.setColor(srgb(input_.accent, 0.6 * strength));
      canvas.drawCircle(at(v), float((6 + 8 * strength) * device_scale), heat);
    }
    SkPaint dot;
    dot.setAntiAlias(true);
    SkPaint ring;
    ring.setAntiAlias(true);
    ring.setStyle(SkPaint::kStroke_Style);
    ring.setStrokeWidth(float(1.5 * device_scale));
    dot.setColor(srgb(input_.accent));
    ring.setColor(srgb(input_.bright));
    for (std::size_t v = 0; v < count; ++v) {
      if (input_.drift[v] <= tolerance) continue;
      canvas.drawCircle(at(v), float(4 * device_scale), dot);
      canvas.drawCircle(at(v), float(4 * device_scale), ring);
    }
    if (input_.worst_label && input_.worst >= 0 && std::size_t(input_.worst) < count) {
      const auto point = at(std::size_t(input_.worst));
      input_.worst_label->draw(canvas, point.x() + float(9 * device_scale),
                               point.y() - float(input_.worst_label->height()) / 2);
    }
  }

  const GameCharacterPreviewInput& input_;
};

std::vector<std::uint8_t> render_game_character_preview(const GameCharacterPreviewInput& input, std::uint32_t width,
                                                        std::uint32_t height, double device_scale) {
  std::vector<std::uint8_t> bgra;
  if (width == 0 || height == 0) return bgra;
  auto working = SkSurfaces::Raster(working_info(int(width), int(height)));
  if (!working) return bgra;
  GameCharacterPreviewFrame(input).draw(*working->getCanvas(), width, height, device_scale);
  // The display pass: the linear working picture to sRGB, into the caller's pixels.
  bgra.resize(std::size_t(width) * std::size_t(height) * 4);
  const auto info = SkImageInfo::Make(int(width), int(height), kBGRA_8888_SkColorType, kPremul_SkAlphaType);
  auto display = SkSurfaces::WrapPixels(info, bgra.data(), std::size_t(width) * 4);
  if (!display) return {};
  SkPaint to_display;
  to_display.setColorFilter(SkColorFilters::LinearToSRGBGamma());
  to_display.setBlendMode(SkBlendMode::kSrc);
  display->getCanvas()->drawImage(working->makeImageSnapshot(), 0, 0, SkSamplingOptions(), &to_display);
  return bgra;
}

std::vector<std::uint8_t> render_game_character_preview_buttons(const core::ViewOrientationGizmo& buttons,
                                                                core::SpatialViewControl active,
                                                                const CanvasBackgroundPalette& palette,
                                                                std::uint32_t width, std::uint32_t height,
                                                                double device_scale) {
  std::vector<std::uint8_t> bgra;
  if (width == 0 || height == 0) return bgra;
  bgra.assign(std::size_t(width) * std::size_t(height) * 4, 0);
  const auto info = SkImageInfo::Make(int(width), int(height), kBGRA_8888_SkColorType, kPremul_SkAlphaType);
  auto surface = SkSurfaces::WrapPixels(info, bgra.data(), std::size_t(width) * 4);
  if (!surface) return {};
  // The shared chrome, as the 3D Preview draws its axis-free view buttons: no editing overlays.
  CanvasOverlay overlay;
  overlay.show_overlays = false;
  overlay.view_orientation = buttons;
  overlay.spatial_view_control = active;
  overlay.background_palette = palette;
  core::EvaluatedScene scene;
  scene.artboard_bounds = {0, 0, double(width) / device_scale, double(height) / device_scale};
  draw_canvas_overlay(*surface->getCanvas(), overlay, scene, width, height, {}, 0, 0, device_scale);
  return bgra;
}

}  // namespace vecto::renderer
