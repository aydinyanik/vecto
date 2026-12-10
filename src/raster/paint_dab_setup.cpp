#include "paint_dab_setup.hpp"
#include "paint_blur_field.hpp"

#include <mutex>

namespace vecto::core {

const std::vector<double>& paint_falloff_radii(int steps) {
  // One table per power of two from 1024 to 65536.
  static std::array<std::once_flag, 7> built;
  static std::array<std::vector<double>, 7> radii;
  const auto level = std::size_t(std::countr_zero(unsigned(steps)) - 10);
  std::call_once(built[level], [&] {
    auto& table = radii[level];
    table.resize(std::size_t(steps) + 1);
    for (int i = 0; i <= steps; ++i) table[std::size_t(i)] = std::sqrt(double(i) / steps);
  });
  return radii[level];
}

bool PaintLayerStroke::setup_dab(const PaintDab& dab, Target target, DabSetup& s) {
  const auto& m = dab.axes;
  const double det = m[0] * m[3] - m[1] * m[2];
  if (!std::isfinite(dab.x) || !std::isfinite(dab.y) || !std::isfinite(det) || std::abs(det) < 1e-9 ||
      !std::isfinite(dab.hardness) || !std::isfinite(dab.flow) ||
      !(dab.flow > 0) || !(settings_.opacity > 0)) return false;
  const bool second = target == Target::secondary;
  const auto* texture = settings_.texture.get();
  const PaintTextureFrame* frame = second ? nullptr : dab.frame.get();
  if (frame) {
    if (frames_.size() <= frame->index) frames_.resize(std::size_t(frame->index) + 1);
    frames_[frame->index] = dab.frame;
  }
  s.frame = frame;
  const bool tipped = frame && texture && texture->tip;
  if (tipped) resolve_textures();
  const auto* tip = s.tip = dab.tip.get();
  // The unit disc bounds the round tip; a shaped tip's own bounds box bounds it,
  // so narrow tips such as ribbon strips never visit their empty surroundings.
  // Inverse maps pixel offsets back into the unit disc.
  const std::array<double, 4> inv = s.inv = {m[3] / det, -m[1] / det, -m[2] / det, m[0] / det};
  double min_x = -(std::hypot(m[0], m[2]) + 1), max_x = -min_x;
  double min_y = -(std::hypot(m[1], m[3]) + 1), max_y = -min_y;
  auto& box = s.box;
  box = {};
  if (tip) {
    // Grow the box by 1.5 px in unit space so the antialiased rim stays inside.
    const double margin = 1.5 * std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3]) / std::abs(det);
    box = {tip->bounds[0] - margin, tip->bounds[1] - margin, tip->bounds[2] + margin, tip->bounds[3] + margin};
    min_x = min_y = 1e30;
    max_x = max_y = -1e30;
    for (const double u : {box[0], box[2]})
      for (const double v : {box[1], box[3]}) {
        min_x = std::min(min_x, u * m[0] + v * m[2]); max_x = std::max(max_x, u * m[0] + v * m[2]);
        min_y = std::min(min_y, u * m[1] + v * m[3]); max_y = std::max(max_y, u * m[1] + v * m[3]);
      }
  }
  if (max_x - min_x > 16384 || max_y - min_y > 16384) return false;
  const double radius_px = s.radius_px = std::sqrt(std::abs(det));
  // Clip in floating point before integer conversion, including finite pointer
  // coordinates outside the representable tile domain.
  constexpr double first_pixel = double(1 - kPaintTileCoordinateLimit) * kPaintTileSize;
  constexpr double last_pixel = double(kPaintTileCoordinateLimit) * kPaintTileSize - 1;
  const auto [clip_left, clip_top, clip_right, clip_bottom] = clip_.value_or(std::array<std::int64_t, 4>{
      std::int64_t(first_pixel), std::int64_t(first_pixel), std::int64_t(last_pixel), std::int64_t(last_pixel)});
  const double left = std::max({first_pixel, double(clip_left), std::floor(dab.x + min_x - 1)});
  const double right = std::min({last_pixel, double(clip_right), std::ceil(dab.x + max_x + 1)});
  const double top = std::max({first_pixel, double(clip_top), std::floor(dab.y + min_y - 1)});
  const double bottom = std::min({last_pixel, double(clip_bottom), std::ceil(dab.y + max_y + 1)});
  if (left > right || top > bottom) return false;
  s.x0 = static_cast<std::int64_t>(left), s.x1 = static_cast<std::int64_t>(right);
  s.y0 = static_cast<std::int64_t>(top), s.y1 = static_cast<std::int64_t>(bottom);
  s.flow = static_cast<float>(std::clamp(dab.flow, 0.0, 1.0));
  s.ceiling = dab.maximum ? 0.F : static_cast<float>(std::max(dab.ceiling, 0.0));
  // |inv * (dx, dy)|^2 = a dx^2 + 2 b dx + c, so each row's covered span is solved
  // exactly and pixels outside the dab ellipse are never visited.
  s.a = inv[0] * inv[0] + inv[1] * inv[1];
  s.cross = inv[0] * inv[2] + inv[1] * inv[3], s.cy = inv[2] * inv[2] + inv[3] * inv[3];
  // Strongly elliptical round dabs (flattened or tilted nibs) take the shaped
  // path, whose rim is measured in pixels along the edge normal.
  const double sum = m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3];
  const double spread = std::sqrt(std::max(0.0, sum * sum - 4 * det * det));
  s.anisotropy = std::sqrt((sum + spread) / std::max(1e-12, sum - spread));
  s.shaped = tip || s.anisotropy > 1.25;
  s.rings = dab.rings.get();
  // Pixel art: a pixel is covered when its center lies a quarter pixel inside
  // the edge, which gives the usual small pixel circles (a 3 px dab is a plus).
  s.aliased = settings_.aliased;
  // Shaped tips: distance-field rim in pixels, and hardness as an inset falloff
  // normalized by the tip's depth (the round tip's depth is its radius).
  s.inverse = {float(inv[0]), float(inv[1]), float(inv[2]), float(inv[3])};
  s.isotropic_scale = s.anisotropy < 1.01 ? static_cast<float>(radius_px) : 0.F;
  s.depth = tip ? float(tip->depth) : 1.F;
  s.soft = static_cast<float>(std::max(1e-6, (1.0 - std::clamp(dab.hardness, 0.0, 1.0)) * s.depth));
  s.texels = tip ? float(PaintTipShape::kSize / (2 * tip->extent)) : 0.F;
  s.texel_origin = tip ? float(tip->extent) : 0.F;
  s.shading = dab.shading;
  s.tip_layers.clear();
  s.height = 0;
  if (tipped)
    for (std::size_t i = 0; i < textures_.size(); ++i) {
      const auto& t = textures_[i];
      if (!t.layer->dab || !t.source) continue;
      auto parameters = frame->layers[i];
      s.height = std::max(s.height, t.layer->height);
      if (t.layer->space == BrushMappingSpace::canvas) {
        // The page's coordinates (frame_coordinates) of the pixel at unit-disc
        // (u, v): x = dab.x + u m[0] + v m[2], y = dab.y + u m[1] + v m[3].
        const double cosine = double(parameters.cosine) * parameters.inverse_tile;
        const double sine = double(parameters.sine) * parameters.inverse_tile;
        s.tip_layers.push_back({&t, parameters, 1.F, true,
                                {m[0] * cosine + m[1] * sine, m[2] * cosine + m[3] * sine,
                                 dab.x * cosine + dab.y * sine + t.layer->offset_s,
                                 -m[0] * sine + m[1] * cosine, -m[2] * sine + m[3] * cosine,
                                 -dab.x * sine + dab.y * cosine + t.layer->offset_t}});
        continue;
      }
      const float scale = .5F / std::max(parameters.tile, .01F);
      const double texels_per_pixel = t.source->density() * scale / std::max(radius_px, 1e-6);
      parameters.level = texels_per_pixel > 1 ? int(std::floor(std::log2(texels_per_pixel))) : 0;
      s.tip_layers.push_back({&t, parameters, scale});
    }
  s.paper = nullptr;
  if (s.tip_layers.empty() && dab.shading[0] > 0 && frame && texture) {
    resolve_textures();
    for (std::size_t i = 0; i < textures_.size() && !s.paper; ++i) {
      const auto& t = textures_[i];
      const auto& layer = *t.layer;
      if (layer.space != BrushMappingSpace::canvas || !layer.deposition || !layer.image || layer.dual || !t.source) continue;
      // The composite's canvas coordinates (frame_coordinates) of the pixel at
      // unit-disc (u, v): x = dab.x + u m[0] + v m[2], y = dab.y + u m[1] + v m[3].
      const auto& p = frame->layers[i];
      const double cosine = double(p.cosine) * p.inverse_tile, sine = double(p.sine) * p.inverse_tile;
      s.paper_coordinates = {m[0] * cosine + m[1] * sine, m[2] * cosine + m[3] * sine,
                             dab.x * cosine + dab.y * sine + layer.offset_s,
                             -m[0] * sine + m[1] * cosine, -m[2] * sine + m[3] * cosine,
                             -dab.x * sine + dab.y * cosine + layer.offset_t};
      s.paper_level = p.level;
      s.paper_cross = 1.F / std::max(1e-6F, std::hypot(dab.shading[1], dab.shading[2]));
      s.paper = &t;
    }
  }
  s.textured = !s.tip_layers.empty() || dab.shading[0] > 0;
  s.spans.clear();
  for (auto ty = paint_blur::floor_div(s.y0, kPaintTileSize); ty <= paint_blur::floor_div(s.y1, kPaintTileSize); ++ty)
    for (auto tx = paint_blur::floor_div(s.x0, kPaintTileSize); tx <= paint_blur::floor_div(s.x1, kPaintTileSize); ++tx) {
      const PaintTileKey key{static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)};
      // Erasing never creates tiles that do not already exist.
      if (!creates_tiles_ && !base_.contains(key) && !work_.contains(key)) continue;
      if (auto* tile = work(key)) s.spans.push_back({key, tile});
    }
  s.image = nullptr;
  s.image_sx = s.image_sy = 0.F;
  if (tip && !tip->image.empty()) {
    const double texels_per_pixel = tip->image.front().width / std::max(1e-9, (tip->bounds[2] - tip->bounds[0]) * radius_px);
    const int level = texels_per_pixel > 1 ? int(std::floor(std::log2(texels_per_pixel))) : 0;
    s.image = &tip->image[std::size_t(std::clamp(level, 0, int(tip->image.size()) - 1))];
    s.image_sx = float(s.image->width / (tip->bounds[2] - tip->bounds[0]));
    s.image_sy = float(s.image->height / (tip->bounds[3] - tip->bounds[1]));
  }
  return true;
}

}  // namespace vecto::core
