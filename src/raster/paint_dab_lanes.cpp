#include "paint_dab_setup.hpp"
#include "paint_simd.hpp"

// Textured dabs' per-pixel coverage and tip grain, four pixels at a time. Each
// function mirrors its scalar form in paint_dab_setup.hpp operation by operation;
// parts without a lane form (image tips, rings, procedural grain, uncommon blend
// modes, std::lerp, texture fetches) call the scalar code per lane.
namespace vecto::core {
namespace {

using paint_simd::Float4;
using paint_simd::splat;
using Lanes = std::array<float, 4>;
using Pixels = std::array<std::uint16_t, 4>;

// The group of pixels from `first`; a short last group repeats its final pixel.
Pixels group(const std::uint16_t* pixels, std::size_t first, std::size_t count) noexcept {
  Pixels at{};
  for (std::size_t k = 0; k < 4; ++k) at[k] = pixels[std::min(first + k, count - 1)];
  return at;
}

Float4 gather(const float* values, const Pixels& at) noexcept {
  return paint_simd::set(values[at[0]], values[at[1]], values[at[2]], values[at[3]]);
}

Float4 from(const Lanes& values) noexcept { return paint_simd::set(values[0], values[1], values[2], values[3]); }

Lanes lanes(Float4 value) noexcept {
  Lanes result{};
  paint_simd::store(result.data(), value);
  return result;
}

void scatter(Float4 value, const Pixels& at, std::size_t valid, float* out) noexcept {
  const auto values = lanes(value);
  for (std::size_t k = 0; k < valid; ++k) out[at[k]] = values[k];
}

Float4 smoothstep(Float4 t) noexcept { return t * t * (splat(3.F) - splat(2.F) * t); }

// brush_grain_deposition with per-pixel height and side.
Float4 grain_deposition(Float4 height, float load, Float4 side, float tilt, float softness) noexcept {
  const Float4 zero = splat(0.F), one = splat(1.F);
  const Float4 lift = one - paint_simd::clamp(splat(.5F) + splat(.5F) * side, zero, one);
  const Float4 squared = lift * lift;
  const Float4 sharp = splat(.1F) + splat(6.4F) * squared * squared * squared;
  const Float4 broad = splat(6.5F) * squared * squared * squared + splat(3.F) * lift * (one - lift) * (one - lift);
  const float soft = std::clamp(softness, 0.F, 1.F), lean = std::clamp(tilt, 0.F, 1.F);
  const Lanes sharps = lanes(sharp), broads = lanes(broad);
  Lanes contacts{};
  for (std::size_t k = 0; k < 4; ++k) contacts[k] = std::lerp(.3F, std::lerp(sharps[k], broads[k], soft), lean);
  const Float4 threshold = one - splat(std::clamp(load, 0.F, 1.F)) * from(contacts);
  if (softness <= 0.F) return paint_simd::clamp((height - threshold) * splat(128.F), zero, one);
  const Float4 center = threshold + splat(float(1.0 / 256));
  const Float4 width = paint_simd::min(splat(std::lerp(float(1.0 / 128), .5F, soft)),
                                       splat(2.F) * paint_simd::min(center, one - center));
  const Float4 t = paint_simd::clamp((height - center) / width + splat(.5F), zero, one);
  return paint_simd::select(center >= one, zero, paint_simd::select(center <= zero, one, smoothstep(t)));
}

// brush_contact_shading with per-pixel coverage and side.
Float4 contact_shading(Float4 coverage, Float4 side, float amount) noexcept {
  const Float4 zero = splat(0.F), one = splat(1.F);
  const Float4 edge = paint_simd::clamp(splat(.5F) + splat(.5F) * side, zero, one);
  const float strength = std::clamp(amount, 0.F, 1.F);
  const Float4 lift = one - edge;
  const Float4 threshold = splat(.5F) + splat(strength) * (splat(.49F) - splat(3.04F) * lift * lift * lift * lift);
  return paint_simd::clamp((coverage - threshold) * splat(1.F + 63.F * strength) + splat(.5F), zero, one);
}

}  // namespace

void PaintLayerStroke::DabSetup::shaped_coverage_lanes(const float* u, const float* v, const std::uint16_t* pixels,
                                                       std::size_t count, float* out) const noexcept {
  if (rings) {
    for (std::size_t i = 0; i < count; ++i) out[pixels[i]] = shaped_coverage(u[pixels[i]], v[pixels[i]]);
    return;
  }
  const Float4 zero = splat(0.F), one = splat(1.F);
  if (image) {
    image_coverage_lanes(u, v, pixels, count, out);
    return;
  }
  constexpr int n = PaintTipShape::kSize;
  for (std::size_t first = 0; first < count; first += 4) {
    const auto at = group(pixels, first, count);
    const Float4 pu = gather(u, at), pv = gather(v, at);
    Float4 d, gu, gv;
    auto inside = zero < one;
    if (tip) {
      // Bilinear distance lookup; outside the domain is outside the tip.
      const Float4 fx = (pu + splat(texel_origin)) * splat(texels) - splat(.5F);
      const Float4 fy = (pv + splat(texel_origin)) * splat(texels) - splat(.5F);
      inside = (fx > splat(-1.F)) & (fy > splat(-1.F)) & (fx < splat(float(n))) & (fy < splat(float(n)));
      // Outside lanes read texel 0 and are discarded.
      const Float4 last = splat(float(n - 2));
      const Float4 ix = paint_simd::select(inside, paint_simd::clamp(paint_simd::floor_small(fx), zero, last), zero);
      const Float4 iy = paint_simd::select(inside, paint_simd::clamp(paint_simd::floor_small(fy), zero, last), zero);
      const auto is = lanes(ix), js = lanes(iy);
      Lanes d00{}, d01{}, d10{}, d11{};
      for (std::size_t k = 0; k < 4; ++k) {
        const float* row = tip->distance.data() + std::size_t(js[k]) * n + std::size_t(is[k]);
        d00[k] = row[0]; d01[k] = row[1]; d10[k] = row[n]; d11[k] = row[n + 1];
      }
      const Float4 tx = paint_simd::clamp(fx - ix, zero, one);
      const Float4 ty = paint_simd::clamp(fy - iy, zero, one);
      const Float4 r00 = from(d00), r01 = from(d01);
      const Float4 r10 = from(d10), r11 = from(d11);
      const Float4 top = r00 + (r01 - r00) * tx, bottom = r10 + (r11 - r10) * tx;
      d = top + (bottom - top) * ty;
      gu = ((r01 - r00) * (one - ty) + (r11 - r10) * ty) * splat(texels);
      gv = (bottom - top) * splat(texels);
    } else {
      const Float4 rho = paint_simd::sqrt(pu * pu + pv * pv);
      const auto away = rho > splat(1e-6F);
      d = rho - one;
      gu = paint_simd::select(away, pu / rho, one);
      gv = paint_simd::select(away, pv / rho, zero);
    }
    // Isotropic dabs scale distances uniformly (|grad d| = 1 in unit space).
    Float4 scale = splat(isotropic_scale);
    if (isotropic_scale == 0.F) {
      const Float4 gx = gu * splat(inverse[0]) + gv * splat(inverse[1]), gy = gu * splat(inverse[2]) + gv * splat(inverse[3]);
      scale = one / paint_simd::max(paint_simd::sqrt(gx * gx + gy * gy), splat(1e-6F));
    }
    Float4 coverage;
    if (aliased) {
      coverage = paint_simd::select(d * scale < splat(-.25F), splat(flow), zero);
    } else {
      const Float4 edge = paint_simd::clamp(splat(.5F) - d * scale, zero, one);
      const Float4 t = paint_simd::clamp(-d / splat(soft), zero, one);
      coverage = paint_simd::min(edge, smoothstep(t)) * splat(flow);
    }
    scatter(paint_simd::select(inside, coverage, zero), at, std::min<std::size_t>(4, count - first), out);
  }
}

void PaintLayerStroke::DabSetup::image_coverage_lanes(const float* u, const float* v, const std::uint16_t* pixels,
                                                      std::size_t count, float* out) const noexcept {
  const Float4 zero = splat(0.F);
  const int width = image->width, image_height = image->height;
  const std::uint8_t* image_texels = image->texels.data();
  // A texel outside the image reads as empty.
  const auto at = [&](int i, int j) {
    return i < 0 || j < 0 || i >= width || j >= image_height ? 0.F : float(image_texels[std::size_t(j) * std::size_t(width) + std::size_t(i)]);
  };
  for (std::size_t first = 0; first < count; first += 4) {
    const auto group_at = group(pixels, first, count);
    const Float4 pu = gather(u, group_at), pv = gather(v, group_at);
    const Float4 fx = (pu - splat(float(tip->bounds[0]))) * splat(image_sx) - splat(.5F);
    const Float4 fy = (pv - splat(float(tip->bounds[1]))) * splat(image_sy) - splat(.5F);
    const auto inside = (fx > splat(-1.F)) & (fy > splat(-1.F)) & (fx < splat(float(width))) & (fy < splat(float(image_height)));
    const Float4 ix = paint_simd::select(inside, paint_simd::floor_small(fx), zero);
    const Float4 iy = paint_simd::select(inside, paint_simd::floor_small(fy), zero);
    const auto is = lanes(ix), js = lanes(iy);
    Lanes t00{}, t10{}, t01{}, t11{};
    for (std::size_t k = 0; k < 4; ++k) {
      const int i = int(is[k]), j = int(js[k]);
      if (i >= 0 && j >= 0 && i + 1 < width && j + 1 < image_height) {
        const std::uint8_t* row = image_texels + std::size_t(j) * std::size_t(width) + std::size_t(i);
        t00[k] = row[0]; t10[k] = row[1]; t01[k] = row[width]; t11[k] = row[width + 1];
      } else {
        t00[k] = at(i, j); t10[k] = at(i + 1, j); t01[k] = at(i, j + 1); t11[k] = at(i + 1, j + 1);
      }
    }
    const Float4 tx = fx - ix, ty = fy - iy;
    const Float4 a00 = from(t00), a10 = from(t10);
    const Float4 a01 = from(t01), a11 = from(t11);
    const Float4 top = a00 + (a10 - a00) * tx, bottom = a01 + (a11 - a01) * tx;
    const Float4 value = (top + (bottom - top) * ty) * splat(1.F / 255.F);
    const Float4 coverage = aliased ? paint_simd::select(value > splat(.5F), splat(flow), zero) : value * splat(flow);
    scatter(paint_simd::select(inside, coverage, zero), group_at, std::min<std::size_t>(4, count - first), out);
  }
}

void PaintLayerStroke::DabSetup::tip_texture_lanes(const float* u, const float* v, const std::uint16_t* pixels,
                                                   std::size_t count, float* out) const noexcept {
  // A leaning tip without grain of its own: its contact, on paper when it has one.
  if (tip_layers.empty()) {
    for (std::size_t i = 0; i < count; ++i) out[pixels[i]] = tip_texture(u[pixels[i]], v[pixels[i]]);
    return;
  }
  const Float4 zero = splat(0.F), one = splat(1.F);
  for (std::size_t first = 0; first < count; first += 4) {
    const auto at = group(pixels, first, count);
    const Float4 pu = gather(u, at), pv = gather(v, at);
    Float4 alpha = one;
    bool deposited = false;
    const Float4 side = pu * splat(shading[1]) + pv * splat(shading[2]);
    const Float4 edge = paint_simd::min(one, paint_simd::sqrt(pu * pu + pv * pv));
    const auto edges = lanes(edge);
    const auto us = lanes(pu), vs = lanes(pv);
    for (const auto& [t, p, scale, canvas, map] : tip_layers) {
      const auto& layer = *t->layer;
      const auto ss = lanes((pu * splat(p.cosine) + pv * splat(p.sine)) * splat(scale));
      const auto rs = lanes((-pu * splat(p.sine) + pv * splat(p.cosine)) * splat(scale));
      Lanes values{};
      for (std::size_t k = 0; k < 4; ++k) {
        const double s = canvas ? map[0] * us[k] + map[1] * vs[k] + map[2] : ss[k] + layer.offset_s;
        const double r = canvas ? map[3] * us[k] + map[4] * vs[k] + map[5] : rs[k] + layer.offset_t;
        values[k] = layer.image ? t->source->sample(s, r * layer.aspect, p.level)
                                : paint_texture_value(layer, *t->source, t->aux, s, r, p.level, edges[k], frame->pressure);
      }
      Float4 value = from(values);
      // Image layers: paint_texture_value's brightness and contrast, after invert.
      if (layer.image) {
        if (layer.invert) value = one - value;
        if (layer.brightness != 0.F || layer.contrast != 0.F) {
          const float k = layer.contrast >= 0.F ? 1.F / std::max(1e-3F, 1.F - layer.contrast) : 1.F + layer.contrast;
          value = paint_simd::clamp((value - splat(.5F)) * splat(k) + splat(.5F) + splat(layer.brightness), zero, one);
        }
      }
      value = layer.deposition ? grain_deposition(value, p.strength, side, shading[0], layer.deposition_softness)
                               : one + (value - one) * splat(p.strength);
      deposited |= layer.deposition;
      Float4 blended;
      if (layer.blend == BrushMaskBlend::multiply) {
        blended = alpha * value;
      } else {
        const auto as = lanes(alpha), bs = lanes(value);
        Lanes mixed{};
        for (std::size_t k = 0; k < 4; ++k) mixed[k] = paint_mask_blend(as[k], bs[k], layer.blend);
        blended = from(mixed);
      }
      alpha = alpha + (blended - alpha) * splat(layer.opacity);
    }
    const Float4 clamped = paint_simd::clamp(alpha, zero, one);
    scatter(deposited ? clamped : contact_shading(clamped, side, shading[0]), at, std::min<std::size_t>(4, count - first), out);
  }
}

bool paint_accumulate_lanes(float* mask, const float* coverage, const float* grain, std::size_t count, bool maximum,
                            float ceiling, bool aliased, float saturated) noexcept {
  const auto one_pixel = [&](float& m, float c, float g) {
    if (m >= saturated) return false;
    if (c > 0.F) c = aliased ? (g >= .5F ? c : 0.F) : c * g;
    float next = maximum ? std::max(m, c) : m + c * (1.F - m);
    if (ceiling > 0.F) next = std::max(m, std::min(next, c * ceiling));
    if (next - m < 1e-6F) return false;
    m = next;
    return true;
  };
  const Float4 zero = splat(0.F), one = splat(1.F);
  bool changed = false;
  std::size_t i = 0;
  for (; i + 4 <= count; i += 4) {
    const Float4 m = paint_simd::load(mask + i), g = paint_simd::load(grain + i);
    Float4 c = paint_simd::load(coverage + i);
    const Float4 grained = aliased ? paint_simd::select(g >= splat(.5F), c, zero) : c * g;
    c = paint_simd::select(c > zero, grained, c);
    Float4 next = maximum ? paint_simd::max(m, c) : m + c * (one - m);
    if (ceiling > 0.F) next = paint_simd::max(m, paint_simd::min(next, c * splat(ceiling)));
    const auto write = (m < splat(saturated)) & ~(next - m < splat(1e-6F));
    if (!paint_simd::any(write)) continue;
    paint_simd::store(mask + i, paint_simd::select(write, next, m));
    changed = true;
  }
  for (; i < count; ++i) changed |= one_pixel(mask[i], coverage[i], grain[i]);
  return changed;
}

}  // namespace vecto::core
