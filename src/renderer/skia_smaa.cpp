#include "skia_smaa.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <smaa/AreaTex.h>
#include <smaa/SearchTex.h>
#include <vector>
#include <cstdio>

namespace vecto::renderer::detail {
namespace {
// Adapted from SMAA.hlsl by Jorge Jimenez, Jose I. Echevarria, Belen Masia,
// Fernando Navarro and Diego Gutierrez, Copyright 2013. See vendor/smaa/LICENSE.txt.
constexpr char kWeights[] = R"(
uniform shader edges;
uniform shader area;
uniform shader search;
uniform int searchSteps;
uniform int diagonalSteps;
float2 E(float2 p) { return edges.eval(p).rg; }
float2 decode(float2 e) {
    e.r *= abs(5.0 * e.r - 3.75);
    return floor(e + .5);
}
float4 decode4(float4 e) {
    e.rb *= abs(5.0 * e.rb - 3.75);
    return floor(e + .5);
}
float2 diagonal(float2 p, float2 direction, bool second, out float2 e) {
    float distance = -1.0;
    float continuation = 1.0;
    if (second) p.x += .25;
    e = float2(0);
    for (int i = 0; i < 16; ++i) {
        if (i >= diagonalSteps || continuation <= .9) break;
        p += direction;
        distance += 1.0;
        e = E(p);
        if (second) e = decode(e);
        continuation = dot(e, float2(.5));
    }
    return float2(distance, continuation);
}
float2 diagonalArea(float2 distance, float2 crossing) {
    return area.eval(20.0 * crossing + distance + float2(80.5, .5)).rg;
}
float2 diagonalWeights(float2 p, float2 e) {
    float2 weights = float2(0);
    float4 d = float4(0);
    float2 end;
    if (e.r > 0.0) {
        d.xz = diagonal(p, float2(-1, 1), false, end);
        d.x += end.y > .9 ? 1.0 : 0.0;
    }
    d.yw = diagonal(p, float2(1, -1), false, end);
    if (d.x + d.y > 2.0) {
        float4 coords = p.xyxy + float4(-d.x + .25, d.x, d.y, -d.y - .25);
        float4 c = float4(E(coords.xy + float2(-1, 0)), E(coords.zw + float2(1, 0)));
        c = decode4(c).yxwz;
        float2 crossing = 2.0 * c.xz + c.yw;
        if (d.z >= .9) crossing.x = 0.0;
        if (d.w >= .9) crossing.y = 0.0;
        weights += diagonalArea(d.xy, crossing);
    }
    d.xz = diagonal(p, float2(-1, -1), true, end);
    if (E(p + float2(1, 0)).r > 0.0) {
        d.yw = diagonal(p, float2(1, 1), true, end);
        d.y += end.y > .9 ? 1.0 : 0.0;
    } else d.yw = float2(0);
    if (d.x + d.y > 2.0) {
        float4 coords = p.xyxy + float4(-d.x, -d.x, d.y, d.y);
        float4 c;
        c.x = E(coords.xy + float2(-1, 0)).g;
        c.y = E(coords.xy + float2(0, -1)).r;
        c.zw = E(coords.zw + float2(1, 0)).gr;
        float2 crossing = 2.0 * c.xz + c.yw;
        if (d.z >= .9) crossing.x = 0.0;
        if (d.w >= .9) crossing.y = 0.0;
        weights += diagonalArea(d.xy, crossing).gr;
    }
    return weights;
}
float searchLength(float2 e, float offset) {
    // Original 66x33 search texture, packed/cropped into 64x16 texels.
    return search.eval(float2(32, -32) * e + float2(66.0 * offset + .5, 32.5)).r;
}
float lineEnd(float2 p, bool vertical, float direction) {
    float2 e = float2(0, 1);
    float2 axis = vertical ? float2(0, 1) : float2(1, 0);
    for (int i = 0; i < 32; ++i) {
        if (i >= searchSteps || e.y <= .8281 || e.x != 0.0) break;
        e = E(p);
        if (vertical) e = e.gr;
        p += axis * (2.0 * direction);
    }
    float offset = 3.25 - (255.0 / 127.0) * searchLength(e, direction < 0.0 ? 0.0 : .5);
    return dot(p, axis) - direction * offset;
}
float2 orthogonalArea(float2 distance, float a, float b) {
    return area.eval(16.0 * floor(4.0 * float2(a, b) + .5) + sqrt(distance) + .5).rg;
}
float2 corner(float2 weights, float2 a, float2 b, float2 distance, bool vertical) {
    float2 side = step(distance.xy, distance.yx);
    float2 rounding = .75 * side / (side.x + side.y);
    float2 factor = float2(1);
    if (vertical) {
        factor.x -= rounding.x * E(a + float2(1, 0)).g;
        factor.x -= rounding.y * E(b + float2(1, 1)).g;
        factor.y -= rounding.x * E(a + float2(-2, 0)).g;
        factor.y -= rounding.y * E(b + float2(-2, 1)).g;
    } else {
        factor.x -= rounding.x * E(a + float2(0, 1)).r;
        factor.x -= rounding.y * E(b + float2(1, 1)).r;
        factor.y -= rounding.x * E(a + float2(0, -2)).r;
        factor.y -= rounding.y * E(b + float2(1, -2)).r;
    }
    return weights * clamp(factor, 0.0, 1.0);
}
half4 main(float2 p) {
    float4 weights = float4(0);
    float2 e = E(p);
    if (e.g > 0.0) {
        weights.rg = diagonalWeights(p, e);
        if (weights.r + weights.g == 0.0) {
            float left = lineEnd(p + float2(-.25, -.125), false, -1.0);
            float right = lineEnd(p + float2(1.25, -.125), false, 1.0);
            float2 d = floor(abs(float2(left, right) - p.x) + .5);
            float a = E(float2(left, p.y - .25)).r;
            float b = E(float2(right + 1.0, p.y - .25)).r;
            weights.rg = corner(orthogonalArea(d, a, b), float2(left, p.y), float2(right, p.y), d, false);
        } else e.r = 0.0;
    }
    if (e.r > 0.0) {
        float top = lineEnd(p + float2(-.125, -.25), true, -1.0);
        float bottom = lineEnd(p + float2(-.125, 1.25), true, 1.0);
        float2 d = floor(abs(float2(top, bottom) - p.y) + .5);
        float a = E(float2(p.x - .25, top)).g;
        float b = E(float2(p.x - .25, bottom + 1.0)).g;
        weights.ba = corner(orthogonalArea(d, a, b), float2(p.x, top), float2(p.x, bottom), d, true);
    }
    return half4(weights);
}
)";
sk_sp<SkImage> lookup(const unsigned char* bytes, int width, int height, int channels) {
  std::vector<unsigned char> rgba(static_cast<std::size_t>(width * height) * 4);
  for (std::size_t i = 0; i < rgba.size() / 4; ++i) {
    rgba[i * 4] = bytes[i * static_cast<std::size_t>(channels)];
    rgba[i * 4 + 1] = channels == 2 ? bytes[i * 2 + 1] : 0;
    rgba[i * 4 + 3] = 255;
  }
  return SkImages::RasterFromPixmapCopy(SkPixmap(
      SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kOpaque_SkAlphaType),
      rgba.data(), static_cast<std::size_t>(width) * 4));
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                      SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
} // namespace
sk_sp<SkShader> smaa_weights_shader(const sk_sp<SkImage>& edges, int steps, int diagonals) {
  static const auto program = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kWeights));
    if (!result.effect) std::fprintf(stderr, "SMAA shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  static const auto area = lookup(areaTexBytes, AREATEX_WIDTH, AREATEX_HEIGHT, 2);
  static const auto search = lookup(searchTexBytes, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1);
  if (!program || !area || !search || !edges) return nullptr;
  SkRuntimeShaderBuilder builder(program);
  builder.child("edges") = raw(edges);
  builder.child("area") = raw(area);
  builder.child("search") = raw(search);
  builder.uniform("searchSteps") = steps;
  builder.uniform("diagonalSteps") = diagonals;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
