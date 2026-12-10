#include "vecto/geometry/brush.hpp"
#include "vecto/core/brush_grain.hpp"

#include <algorithm>
#include <array>
#include <cmath>

// CPU reference for smooth brush texture masks. The Skia shader in
// src/renderer/skia_brush_texture.cpp mirrors this arithmetic in float precision.
namespace vecto::geometry {
namespace {
float fract(float x) { return x - std::floor(x); }
// Sine-free hash (Dave Hoskins), stable in 32-bit float on CPU and GPU. A second
// round fed by the first breaks the diagonal correlation of a single round on
// stretched integer lattices.
float hash_round(float x, float y) {
  float a = fract(x * .1031f), b = fract(y * .1031f), c = fract(x * .1031f);
  const float d = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
  a += d; b += d; c += d;
  return fract((a + b) * c);
}
float hash(float x, float y) {
  const float first = hash_round(x, y);
  return hash_round(y + first * 57.31f, x - first * 31.7f);
}
// Smooth value noise in [0, 1]; lattice coordinates wrap to keep float precision.
float value_noise(float x, float y, float seed) {
  const float ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
  // Wrap each lattice corner separately (continuous across the wrap) and offset
  // it away from the origin, where this hash correlates along rays.
  const auto wrap = [](float v) { return v - 4096.f * std::floor(v / 4096.f); };
  const float x0 = wrap(ix) + seed + 213.7f, x1 = wrap(ix + 1) + seed + 213.7f;
  const float y0 = wrap(iy) + 71.3f, y1 = wrap(iy + 1) + 71.3f;
  const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  return std::lerp(std::lerp(hash(x0, y0), hash(x1, y0), sx), std::lerp(hash(x0, y1), hash(x1, y1), sx), sy);
}
// Four octaves at a non-integer lacunarity, each rotated and offset, so no
// wavelength or lattice direction dominates.
float fbm(float x, float y, float seed) {
  float value = 0, amplitude = 1, total = 0;
  for (int octave = 0; octave < 4; ++octave) {
    value += amplitude * value_noise(x, y, seed + float(octave) * 19.1f);
    total += amplitude; amplitude *= .5f;
    const float rx = 1.656f * x - 1.242f * y + 17.3f, ry = 1.242f * x + 1.656f * y + 9.1f;
    x = rx; y = ry;
  }
  return value / total;
}
// Unrotated octaves keep an anisotropic pattern pointing along its own axis.
float streaks(float x, float y, float seed) {
  float value = 0, amplitude = 1, total = 0;
  for (int octave = 0; octave < 3; ++octave) {
    value += amplitude * value_noise(x + float(octave) * 17.3f, y + float(octave) * 9.1f, seed + float(octave) * 19.1f);
    total += amplitude; amplitude *= .5f; x *= 2; y *= 2;
  }
  return value / total;
}
// Domain warping bends the sampling space by low-frequency noise, breaking the
// regular rhythm that makes plain noise read as procedural.
void warp(float& x, float& y, float seed, float amount) {
  const float wx = fbm(x * .5f + 5.2f, y * .5f + 1.3f, seed + 41) - .5f;
  const float wy = fbm(x * .5f + 1.7f, y * .5f + 9.2f, seed + 43) - .5f;
  x += amount * wx; y += amount * wy;
}
// Distance to the nearest jittered feature point (Worley F1), scaled by a random
// size per point so pits vary from tiny to large instead of forming an even mesh.
float cellular(float x, float y, float seed) {
  const float ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
  const auto wrap = [](float v) { return v - 4096.f * std::floor(v / 4096.f); };
  float nearest = 8;
  for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
    const float cx = wrap(ix + float(i)) + seed + 213.7f, cy = wrap(iy + float(j)) + 71.3f;
    const float px = float(i) + hash(cx, cy) - fx, py = float(j) + hash(cx + 19.19f, cy + 7.73f) - fy;
    const float size = .45f + .9f * hash(cx + 3.3f, cy + 5.9f);
    nearest = std::min(nearest, std::sqrt(px * px + py * py) / size);
  }
  return nearest;
}
// Paper tooth height: pits at two scales plus fine fibre noise, all warped.
float tooth(float x, float y, float seed) {
  warp(x, y, seed, .6f);
  return .55f * cellular(x, y, seed) + .3f * cellular(x * 2.3f + 7.1f, y * 2.3f + 3.7f, seed + 5) +
         .15f * fbm(x * 6, y * 6, seed + 9);
}
float smooth(float low, float high, float x) {
  const float t = std::clamp((x - low) / (high - low), 0.f, 1.f);
  return t * t * (3 - 2 * t);
}
// `edge` is the distance across the stroke relative to its half-width (1 = edge).
float procedural(core::BrushTexture kind, float x, float y, float seed, float edge, float pressure) {
  // Dry media skip more of the tooth toward the edge, where pressure is lightest,
  // and less under firm pressure, which pushes pigment into the pits.
  const float fray = smooth(.35f, .9f, edge);
  const float press = (.55f - pressure) * .25f;
  switch (kind) {
    // Dry pigment catches on the paper tooth and skips its pits.
    case core::BrushTexture::chalk: return smooth(.2f + .1f * fray + .5f * press, .32f + .1f * fray + .5f * press, tooth(x * 7, y * 7, seed));
    case core::BrushTexture::charcoal:
      return smooth(.18f + .1f * fray, .42f + .1f * fray, .75f * tooth(x * 5, y * 5, seed) + .25f * streaks(x * .8f, y * 9, seed + 3));
    case core::BrushTexture::soft: {
      warp(x, y, seed, 1.2f);
      return .5f + .5f * fbm(x * 6, y * 6, seed);
    }
    case core::BrushTexture::dry: {
      float wx = x, wy = y;
      warp(wx, wy, seed, .25f);
      return smooth(.3f, .7f, streaks(wx * 2.5f, wy * 24, seed)) * (.55f + .45f * smooth(.15f, .45f, tooth(x * 6, y * 6, seed + 11)));
    }
    case core::BrushTexture::watercolor: {
      float wx = x * 1.5f, wy = y * 1.5f;
      warp(wx, wy, seed, 1.4f);
      const float n = fbm(wx, wy, seed);
      const float granules = .75f + .25f * smooth(0.f, .3f, cellular(x * 18, y * 18, seed + 7));
      return (.35f + .65f * n * n) * granules;
    }
    // Wax catches only on tooth peaks, leaving fine transparent speckle.
    case core::BrushTexture::crayon: {
      // The silhouette itself dissolves: toward the edge only the highest tooth keeps wax.
      const float edge_fray = smooth(.5f, 1.f, edge);
      // Paper is uneven: coverage drifts in broad patches, and a sparse set of
      // larger pits opens bigger voids between the fine tooth.
      const float patch = .07f * (2 * fbm(x * .8f + 3.1f, y * .8f + 1.7f, seed + 77) - 1);
      const float voids = .12f * (1 - smooth(.08f, .22f, cellular(x * 1.6f + 9.3f, y * 1.6f + 2.1f, seed + 81)));
      const float h = tooth(x * 7, y * 7, seed) - voids;
      const float t = .31f + .3f * edge_fray + patch + press;
      return smooth(t, t + .06f, h);
    }
    default: return smooth(.12f, .5f, tooth(x * 9, y * 9, seed));
  }
}
float image_sample(const core::BrushTextureImage& image, float x, float y) {
  const float fx = x * float(image.width) - .5f, fy = y * float(image.height) - .5f;
  const float ix = std::floor(fx), iy = std::floor(fy), tx = fx - ix, ty = fy - iy;
  const auto texel = [&](float px, float py) {
    const auto wrap = [](float v, std::uint32_t n) { return std::uint32_t(v - float(n) * std::floor(v / float(n))) % n; };
    return float(image.pixels[wrap(py, image.height) * image.width + wrap(px, image.width)]) / 255.f;
  };
  return std::lerp(std::lerp(texel(ix, iy), texel(ix + 1, iy), tx), std::lerp(texel(ix, iy + 1), texel(ix + 1, iy + 1), tx), ty);
}
}  // namespace

double brush_texture_alpha(const BrushTextureMask& mask, core::Point local) noexcept {
  if (mask.field_width <= 0 || mask.field_height <= 0 || mask.frames <= 0) return 1;
  const auto& m = mask.to_field;
  const float qx = float(m.a * local.x + m.c * local.y + m.tx), qy = float(m.b * local.x + m.d * local.y + m.ty);
  const float cell_x = float(mask.field_bounds.width / mask.field_width), cell_y = float(mask.field_bounds.height / mask.field_height);
  const float tx = (qx - float(mask.field_bounds.x)) / cell_x - .5f, ty = (qy - float(mask.field_bounds.y)) / cell_y - .5f;
  const float ix = std::floor(tx), iy = std::floor(ty), fx = tx - ix, fy = ty - iy;
  const auto texel = [&](float x, float y, int channel) {
    const int cx = std::clamp(int(x), 0, mask.field_width - 1), cy = std::clamp(int(y), 0, mask.field_height - 1);
    return mask.field[(std::size_t(cy) * std::size_t(mask.field_width) + std::size_t(cx)) * 4 + std::size_t(channel)];
  };
  // Texels on different stroke branches (crossings, tight turns) must not be
  // blended into meaningless coordinates; use the nearest texel there instead.
  // Neighbours on one branch differ in stroke distance by about a texel.
  const std::array<float, 4> along_texels{texel(ix, iy, 0), texel(ix + 1, iy, 0), texel(ix, iy + 1, 0), texel(ix + 1, iy + 1, 0)};
  const bool split = *std::ranges::max_element(along_texels) - *std::ranges::min_element(along_texels) > 4 * std::max(cell_x, cell_y);
  const auto field = [&](int channel) {
    if (split) return texel(fx < .5f ? ix : ix + 1, fy < .5f ? iy : iy + 1, channel);
    return std::lerp(std::lerp(texel(ix, iy, channel), texel(ix + 1, iy, channel), fx),
                     std::lerp(texel(ix, iy + 1, channel), texel(ix + 1, iy + 1, channel), fx), fy);
  };
  const float along = field(0), across = field(1), frame = std::clamp(field(2), 0.f, float(mask.frames - 1));
  const int f0 = int(frame), f1 = std::min(f0 + 1, mask.frames - 1);
  const float ft = frame - float(f0);
  const float half = mask.half_widths.empty() ? 0.f : std::lerp(mask.half_widths[std::size_t(f0)], mask.half_widths[std::size_t(f1)], ft);
  const float edge = std::abs(across) / std::max(1e-3f, half);
  const float pressure = mask.pressures.empty() ? .55f : std::lerp(mask.pressures[std::size_t(f0)], mask.pressures[std::size_t(f1)], ft);
  float alpha = 1, side = 0, tilt = 0;
  bool deposited = false;
  if (!mask.shading.empty()) {
    const auto& a = mask.shading[std::size_t(f0)]; const auto& b = mask.shading[std::size_t(f1)];
    side = 2 * (along * std::lerp(a[1],b[1],ft) + across * std::lerp(a[2],b[2],ft));
    tilt = std::lerp(a[0],b[0],ft);
  }
  for (std::size_t i = 0; i < mask.layers.size(); ++i) {
    const auto& layer = mask.layers[i];
    const auto parameter = [&](int component) {
      const auto at = [&](int f) { return mask.parameters[(i * std::size_t(mask.frames) + std::size_t(f)) * 4 + std::size_t(component)]; };
      return std::lerp(at(f0), at(f1), ft);
    };
    const float tile = std::max(.01f, parameter(0)), cosine = parameter(1), sine = parameter(2), strength = parameter(3);
    // Movement scales the along coordinate of along-stroke grain: 0 drags it with the brush.
    const bool canvas = layer.space == core::BrushMappingSpace::canvas;
    const float movement = layer.space == core::BrushMappingSpace::along_stroke ? float(std::clamp(layer.movement, 0., 1.)) : 1.f;
    const float x = canvas ? qx : along * movement;
    const float y = canvas ? qy : across;
    const float ox = i * 2 + 1 < mask.offsets.size() ? mask.offsets[i * 2] : 0.f;
    const float oy = i * 2 + 1 < mask.offsets.size() ? mask.offsets[i * 2 + 1] : 0.f;
    const float rx = (x * cosine + y * sine) / tile + ox, ry = (-x * sine + y * cosine) / tile + oy;
    float value;
    if (!layer.image.pixels.empty()) {
      const float aspect = layer.lock_aspect ? float(layer.image.width) / float(layer.image.height) : 1.f;
      value = image_sample(layer.image, rx, ry * aspect);
    } else value = procedural(layer.procedural, rx, ry, float(std::fmod(mask.seed, 1024.)) * 17.13f + float(i) * 311.7f, edge, pressure);
    if (layer.invert) value = 1 - value;
    value = core::brush_grain_value(value, float(layer.brightness), float(layer.contrast));
    const bool contact = layer.space == core::BrushMappingSpace::tip;
    value = layer.deposition ? core::brush_grain_deposition(value, strength, side, contact ? tilt : 0.f, float(layer.deposition_softness))
        : std::lerp(1.f, value, strength);
    deposited |= layer.deposition && contact;
    alpha = std::lerp(alpha, core::brush_mask_blend(alpha, value, layer.blend), float(layer.opacity));
  }
  // No grain in the tip: the lean shapes the contact itself.
  if (mask.layers.empty() && !mask.shading.empty()) alpha = core::brush_lean_contact(side, tilt);
  else if (!deposited) alpha = core::brush_contact_shading(alpha, side, tilt);
  return std::clamp(alpha, 0.f, 1.f);
}
}  // namespace vecto::geometry
