#include "composition_proof_scene_draw.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <algorithm>

namespace vecto::renderer::windows {
namespace {

SkColor sk_color(vecto::application::ProofColor color) noexcept {
  return SkColorSetARGB(color.alpha, color.red, color.green, color.blue);
}

}  // namespace

void draw_composition_proof_scene(
    SkCanvas& canvas, vecto::application::PhysicalSize physical_size) {
  const auto& scene = vecto::application::immutable_composition_proof_scene();
  canvas.clear(sk_color(scene.canvas));
  const float scale = std::min(static_cast<float>(physical_size.width) / 1024.0F,
                               static_cast<float>(physical_size.height) / 720.0F);
  const float offset_x = (static_cast<float>(physical_size.width) - 1024.0F * scale) * 0.5F;
  const float offset_y = (static_cast<float>(physical_size.height) - 720.0F * scale) * 0.5F;
  canvas.save();
  canvas.translate(offset_x, offset_y);
  canvas.scale(scale, scale);
  SkPaint paint;
  paint.setAntiAlias(true);
  const auto draw_rect = [&](const vecto::application::ProofRect& rect) {
    paint.setColor(sk_color(rect.fill));
    canvas.drawRoundRect(SkRect::MakeXYWH(rect.x, rect.y, rect.width, rect.height),
                         rect.corner_radius, rect.corner_radius, paint);
  };
  draw_rect(scene.artboard);
  for (const auto& accent : scene.accents) {
    draw_rect(accent);
  }
  canvas.restore();
}

}  // namespace vecto::renderer::windows
