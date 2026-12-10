#include "skia_optical_flow.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// Flow textures are data, not color: no color space, so Skia never converts them.
SkImageInfo data_info(int width, int height) {
  return SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType);
}
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  return result.effect;
}

// Perceptual luma of both frames, box-filtered from source resolution. Stored as
// (A, B) so every later pass fetches both frames with one texture read.
constexpr const char* kLumaPair = R"(
  uniform shader a; uniform shader b;
  uniform float factor;
  float luma(float4 c) { return sqrt(max(dot(c.rgb, float3(.2126, .7152, .0722)), 0)); }
  half4 main(float2 p) {
    float2 s = p * factor;
    if (factor < 1.5) return half4(half(luma(float4(a.eval(s)))), half(luma(float4(b.eval(s)))), 0, 1);
    float q = factor * .25;
    float2 o0 = float2(-q, -q), o1 = float2(q, -q), o2 = float2(-q, q), o3 = float2(q, q);
    float la = luma(float4(a.eval(s + o0))) + luma(float4(a.eval(s + o1))) + luma(float4(a.eval(s + o2))) + luma(float4(a.eval(s + o3)));
    float lb = luma(float4(b.eval(s + o0))) + luma(float4(b.eval(s + o1))) + luma(float4(b.eval(s + o2))) + luma(float4(b.eval(s + o3)));
    return half4(half(la * .25), half(lb * .25), 0, 1);
  }
)";
// 2x2 box reduction through one bilinear tap at the shared texel corner.
constexpr const char* kHalve = R"(
  uniform shader source;
  half4 main(float2 p) { return source.eval(p * 2); }
)";
// Dense Inverse Search: one output texel per 8x8 patch at stride 4. Forward
// (A template, B target) and backward (B template, A target) in the same pass.
// Inverse-compositional Gauss-Newton with mean-normalized residuals tolerates
// global brightness changes; the Hessian is computed once per patch.
constexpr const char* kSearch = R"(
  uniform shader pair; uniform shader prior;
  uniform float priorScale; uniform float2 size;
  // Mean-normalized SSD of the patch at displacement u.
  float cost(float2 origin, float2 u, float2 tsel, float2 isel) {
    float sT = 0, sI = 0, sTT = 0, sII = 0, sTI = 0;
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
      float2 q = origin + float2(float(x), float(y)) + .5;
      float t = dot(float2(pair.eval(q).rg), tsel), i = dot(float2(pair.eval(q + u).rg), isel);
      sT += t; sI += i; sTT += t * t; sII += i * i; sTI += t * i;
    }
    float d = (sI - sT) / 64;
    return sII - 2 * sTI + sTT - 64 * d * d;
  }
  float2 refine(float2 origin, float2 seed, float2 tsel, float2 isel) {
    float2 u = seed;
    float h11 = 0, h12 = 0, h22 = 0, sgx = 0, sgy = 0, sgxT = 0, sgyT = 0;
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
      float2 q = origin + float2(float(x), float(y)) + .5;
      float t = dot(float2(pair.eval(q).rg), tsel);
      float gx = .5 * (dot(float2(pair.eval(q + float2(1, 0)).rg), tsel) - dot(float2(pair.eval(q - float2(1, 0)).rg), tsel));
      float gy = .5 * (dot(float2(pair.eval(q + float2(0, 1)).rg), tsel) - dot(float2(pair.eval(q - float2(0, 1)).rg), tsel));
      h11 += gx * gx; h12 += gx * gy; h22 += gy * gy; sgx += gx; sgy += gy; sgxT += gx * t; sgyT += gy * t;
    }
    // Centered Hessian (mean normalization), Tikhonov-regularized for flat patches.
    h11 -= sgx * sgx / 64; h12 -= sgx * sgy / 64; h22 -= sgy * sgy / 64;
    h11 += 1e-4; h22 += 1e-4;
    float det = h11 * h22 - h12 * h12;
    for (int it = 0; it < ITERATIONS; ++it) {
      float sI = 0, sgxI = 0, sgyI = 0;
      for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
        float2 q = origin + float2(float(x), float(y)) + .5;
        float gx = .5 * (dot(float2(pair.eval(q + float2(1, 0)).rg), tsel) - dot(float2(pair.eval(q - float2(1, 0)).rg), tsel));
        float gy = .5 * (dot(float2(pair.eval(q + float2(0, 1)).rg), tsel) - dot(float2(pair.eval(q - float2(0, 1)).rg), tsel));
        float i = dot(float2(pair.eval(q + u).rg), isel);
        sI += i; sgxI += gx * i; sgyI += gy * i;
      }
      float2 bvec = float2(sgxI - sgxT, sgyI - sgyT);
      float2 du = float2(h22 * bvec.x - h12 * bvec.y, h11 * bvec.y - h12 * bvec.x) / det;
      float len = length(du);
      if (len > 2) du *= 2 / len;
      u -= du;
      // Coarse-to-fine leaves only a few pixels of residual motion per level.
      float2 offset = u - seed;
      float reach = length(offset);
      if (reach > 4) u = seed + offset * (4 / reach);
    }
    // Gauss-Newton can diverge on ambiguous texture: never return a worse fit.
    return cost(origin, u, tsel, isel) <= cost(origin, seed, tsel, isel) ? u : seed;
  }
  half4 main(float2 p) {
    float2 origin = min(floor(p) * 4, max(size - 8, float2(0)));
    float4 seed = priorScale > 0 ? float4(prior.eval((origin + 4) * .5)) * priorScale : float4(0);
    float2 f = refine(origin, seed.rg, float2(1, 0), float2(0, 1));
    float2 b = refine(origin, seed.ba, float2(0, 1), float2(1, 0));
    return half4(half2(f), half2(b));
  }
)";
// Each pixel blends the (up to) 2x2 patches covering it, weighted by inverse
// photometric error so patches straddling motion boundaries yield to good fits.
constexpr const char* kDensify = R"(
  uniform shader pair; uniform shader patches;
  uniform float2 grid; uniform float2 size; uniform float eps;
  half4 main(float2 p) {
    float2 ab = float2(pair.eval(p).rg);
    float4 sum = float4(0); float2 weight = float2(0);
    float2 base = floor(p / 4) - 1;
    for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
      float2 cell = clamp(base + float2(float(i), float(j)), float2(0), grid - 1);
      float2 origin = min(cell * 4, max(size - 8, float2(0)));
      if (any(lessThan(p, origin)) || any(greaterThanEqual(p, origin + 8))) continue;
      float4 u = float4(patches.eval(cell + .5));
      // Squared inverse error: the best-fitting patch dominates at motion boundaries.
      float ef = max(eps, abs(float(pair.eval(p + u.rg).g) - ab.r)), eb = max(eps, abs(float(pair.eval(p + u.ba).r) - ab.g));
      float wf = 1 / (ef * ef), wb = 1 / (eb * eb);
      sum += float4(u.rg * wf, u.ba * wb); weight += float2(wf, wb);
    }
    if (weight.x <= 0) {
      float4 u = float4(patches.eval(clamp(floor(p / 4), float2(0), grid - 1) + .5));
      return half4(u);
    }
    return half4(half2(sum.rg / weight.x), half2(sum.ba / weight.y));
  }
)";
// One Jacobi step of edge-aware Horn-Schunck, linearized around the densified
// flow: neighbors only smooth together where the template image is similar, so
// motion does not bleed across object boundaries.
constexpr const char* kRefine = R"(
  uniform shader pair; uniform shader flow; uniform shader base;
  uniform float alpha;
  float2 step(float2 p, float2 ubar, float2 u0, float2 tsel, float2 isel) {
    float t = dot(float2(pair.eval(p).rg), tsel);
    float2 q = p + u0;
    float i = dot(float2(pair.eval(q).rg), isel);
    float ix = .5 * (dot(float2(pair.eval(q + float2(1, 0)).rg), isel) - dot(float2(pair.eval(q - float2(1, 0)).rg), isel));
    float iy = .5 * (dot(float2(pair.eval(q + float2(0, 1)).rg), isel) - dot(float2(pair.eval(q - float2(0, 1)).rg), isel));
    float2 g = float2(ix, iy);
    float r = i - t + dot(g, ubar - u0);
    return ubar - g * r / (alpha + dot(g, g));
  }
  half4 main(float2 p) {
    float2 center = float2(pair.eval(p).rg);
    float4 sum = float4(0); float2 weight = float2(0);
    for (int k = 0; k < 4; ++k) {
      float2 o = k == 0 ? float2(1, 0) : k == 1 ? float2(-1, 0) : k == 2 ? float2(0, 1) : float2(0, -1);
      float2 d = float2(pair.eval(p + o).rg) - center;
      float2 w = exp(-d * d * 400);
      sum += float4(flow.eval(p + o)) * float4(w.x, w.x, w.y, w.y); weight += w;
    }
    float4 avg = sum / max(float4(weight.x, weight.x, weight.y, weight.y), 1e-4);
    float4 u0 = float4(base.eval(p));
    return half4(half2(step(p, avg.rg, u0.rg, float2(1, 0), float2(0, 1))),
                 half2(step(p, avg.ba, u0.ba, float2(0, 1), float2(1, 0))));
  }
)";
// Per-pixel candidate selection: keep the nearby flow (own or up to 3 px away)
// that best explains a small window, so boundary pixels snap to the motion of
// the surface they belong to instead of an average of both sides.
constexpr const char* kSelect = R"(
  uniform shader pair; uniform shader flow;
  float cost(float2 p, float2 u, float2 tsel, float2 isel) {
    float e = 0;
    for (int k = 0; k < 5; ++k) {
      float2 o = k == 0 ? float2(0) : k == 1 ? float2(1, 0) : k == 2 ? float2(-1, 0) : k == 3 ? float2(0, 1) : float2(0, -1);
      e += abs(dot(float2(pair.eval(p + o + u).rg), isel) - dot(float2(pair.eval(p + o).rg), tsel));
    }
    return e;
  }
  half4 main(float2 p) {
    float4 own = float4(flow.eval(p));
    float2 bestF = own.rg, bestB = own.ba;
    float costF = cost(p, own.rg, float2(1, 0), float2(0, 1)), costB = cost(p, own.ba, float2(0, 1), float2(1, 0));
    for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
      if (i == 0 && j == 0) continue;
      float4 u = float4(flow.eval(p + float2(float(i), float(j)) * 3));
      // A small bias keeps the own flow unless a neighbor is clearly better.
      float cf = cost(p, u.rg, float2(1, 0), float2(0, 1)) + .01, cb = cost(p, u.ba, float2(0, 1), float2(1, 0)) + .01;
      if (cf < costF) { costF = cf; bestF = u.rg; }
      if (cb < costB) { costB = cb; bestB = u.ba; }
    }
    return half4(half2(bestF), half2(bestB));
  }
)";
// Per-pixel residuals feeding the scene-cut decision (reduced to 1x1 on the GPU).
constexpr const char* kResidual = R"(
  uniform shader pair; uniform shader flow;
  half4 main(float2 p) {
    float2 ab = float2(pair.eval(p).rg);
    float4 u = float4(flow.eval(p));
    float warped = float(pair.eval(p + u.rg).g);
    float backward = float(pair.eval(p + u.ba).r);
    return half4(half(abs(warped - ab.r)), half(abs(ab.g - ab.r)),
                 half(abs(backward - ab.g)), half(abs(ab.g - ab.r)));
  }
)";

struct Programs final {
  sk_sp<SkRuntimeEffect> luma, halve, densify, refine, select, residual;
  std::map<int, sk_sp<SkRuntimeEffect>> search;
};
const Programs& programs() {
  static const Programs compiled = [] {
    Programs p;
    p.luma = compile(kLumaPair); p.halve = compile(kHalve); p.densify = compile(kDensify);
    p.refine = compile(kRefine); p.select = compile(kSelect); p.residual = compile(kResidual);
    // SkSL loops need constant bounds: compile every tier's iteration count up front
    // so no shader compiles happen during interactive playback.
    for (int iterations : {4, 6, 10}) {
      std::string source = kSearch;
      source.replace(source.find("ITERATIONS"), 10, std::to_string(iterations));
      p.search[iterations] = compile(source);
    }
    return p;
  }();
  return compiled;
}

class DisFlowEstimator final : public FlowEstimator {
 public:
  std::optional<FlowField> estimate(SkCanvas& target, const sk_sp<SkImage>& a, const sk_sp<SkImage>& b,
      const FlowSettings& settings, SceneDrawMetrics& metrics) const override {
    const auto& p = programs();
    const auto search_it = p.search.find(settings.search_iterations);
    if (!a || !b || !p.luma || !p.halve || !p.densify || !p.refine || !p.select || !p.residual ||
        search_it == p.search.end() || !search_it->second) return {};
    // Finest level: tier downscale, then bounded by on-screen size.
    int shift = std::clamp(settings.downscale_shift, 0, 4);
    while (settings.max_width > 0 && shift < 4 && (a->width() >> shift) > settings.max_width * 2) ++shift;
    const float factor = float(1 << shift);
    const int width = std::max(8, int(std::ceil(a->width() / factor)));
    const int height = std::max(8, int(std::ceil(a->height() / factor)));
    std::size_t bytes{};
    const auto surface = [&](int w, int h) {
      auto s = target.makeSurface(data_info(w, h));
      if (s) { ++metrics.effect_surface_allocations; bytes += std::size_t(w) * h * 8; }
      return s;
    };
    const auto run = [&](SkSurface& out, sk_sp<SkShader> shader) {
      if (!shader) return false;
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
      out.getCanvas()->drawPaint(paint); ++metrics.draw_calls; return true;
    };
    const SkSamplingOptions linear(SkFilterMode::kLinear), nearest(SkFilterMode::kNearest);
    const auto raw = [](const sk_sp<SkImage>& image, const SkSamplingOptions& sampling) {
      return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, sampling);
    };
    // Pyramid of luma pairs.
    std::vector<sk_sp<SkImage>> levels;
    {
      auto s = surface(width, height);
      if (!s) return {};
      SkRuntimeShaderBuilder builder(p.luma);
      builder.child("a") = raw(a, linear); builder.child("b") = raw(b, linear);
      builder.uniform("factor") = factor;
      if (!run(*s, builder.makeShader())) return {};
      levels.push_back(s->makeImageSnapshot());
    }
    const int coarsest = std::max(16, settings.coarsest_extent);
    while (levels.size() < 9) {
      const auto& top = levels.back();
      if (std::min(top->width(), top->height()) / 2 < coarsest) break;
      auto s = surface(std::max(1, top->width() / 2), std::max(1, top->height() / 2));
      if (!s) return {};
      SkRuntimeShaderBuilder builder(p.halve);
      builder.child("source") = raw(top, linear);
      if (!run(*s, builder.makeShader())) return {};
      levels.push_back(s->makeImageSnapshot());
    }
    // Coarse to fine.
    sk_sp<SkImage> flow;
    sk_sp<SkImage> residual_source, residual_flow;
    const float eps = .002F + .06F * settings.smoothness * settings.smoothness;
    const float alpha = .0004F + .02F * settings.smoothness;
    for (int level = int(levels.size()) - 1; level >= 0; --level) {
      const auto& pair = levels[std::size_t(level)];
      const int w = pair->width(), h = pair->height();
      const int gw = std::max(1, (w - 8) / 4 + 1), gh = std::max(1, (h - 8) / 4 + 1);
      auto patches = surface(gw, gh);
      auto dense = surface(w, h);
      if (!patches || !dense) return {};
      SkRuntimeShaderBuilder search(search_it->second);
      search.child("pair") = raw(pair, linear);
      search.child("prior") = flow ? raw(flow, linear) : SkShaders::Color(SK_ColorTRANSPARENT);
      search.uniform("priorScale") = flow ? 2.F : 0.F;
      search.uniform("size") = SkV2{float(w), float(h)};
      if (!run(*patches, search.makeShader())) return {};
      SkRuntimeShaderBuilder densify(p.densify);
      densify.child("pair") = raw(pair, linear);
      densify.child("patches") = raw(patches->makeImageSnapshot(), nearest);
      densify.uniform("grid") = SkV2{float(gw), float(gh)};
      densify.uniform("size") = SkV2{float(w), float(h)};
      densify.uniform("eps") = eps;
      if (!run(*dense, densify.makeShader())) return {};
      flow = dense->makeImageSnapshot();
      if (level < settings.refine_levels && settings.refine_iterations > 0) {
        auto base = flow;
        std::array<sk_sp<SkSurface>, 2> ping{surface(w, h), surface(w, h)};
        if (!ping[0] || !ping[1]) return {};
        for (int i = 0; i < settings.refine_iterations; ++i) {
          SkRuntimeShaderBuilder refine(p.refine);
          refine.child("pair") = raw(pair, linear);
          refine.child("flow") = raw(flow, nearest);
          refine.child("base") = raw(base, nearest);
          refine.uniform("alpha") = alpha;
          auto& out = ping[std::size_t(i % 2)];
          if (!run(*out, refine.makeShader())) return {};
          flow = out->makeImageSnapshot();
        }
      }
      {
        auto selected = surface(w, h);
        if (!selected) return {};
        SkRuntimeShaderBuilder select(p.select);
        select.child("pair") = raw(pair, linear);
        select.child("flow") = raw(flow, nearest);
        if (!run(*selected, select.makeShader())) return {};
        flow = selected->makeImageSnapshot();
      }
      // Scene-cut statistics come from a small level: few reduction passes.
      if (!residual_source && std::max(w, h) <= 256) { residual_source = pair; residual_flow = flow; }
    }
    if (!residual_source) { residual_source = levels.front(); residual_flow = flow; }
    auto residual_surface = surface(residual_source->width(), residual_source->height());
    if (!residual_surface) return {};
    SkRuntimeShaderBuilder residual(p.residual);
    residual.child("pair") = raw(residual_source, linear);
    residual.child("flow") = raw(residual_flow, nearest);
    if (!run(*residual_surface, residual.makeShader())) return {};
    auto reduced = residual_surface->makeImageSnapshot();
    while (reduced->width() > 1 || reduced->height() > 1) {
      auto s = surface(std::max(1, (reduced->width() + 1) / 2), std::max(1, (reduced->height() + 1) / 2));
      if (!s) return {};
      SkRuntimeShaderBuilder builder(p.halve);
      builder.child("source") = raw(reduced, linear);
      if (!run(*s, builder.makeShader())) return {};
      reduced = s->makeImageSnapshot();
    }
    FlowField field;
    field.flow = std::move(flow);
    field.residual = std::move(reduced);
    field.scale = float(width) / float(a->width());
    // Retained bytes: the final flow and the 1x1 residual. Intermediates are transient.
    field.bytes = std::size_t(width) * height * 8 + 8;
    (void)bytes;
    return field;
  }
};
} // namespace

const FlowEstimator& dis_flow_estimator() {
  static const DisFlowEstimator estimator;
  return estimator;
}
} // namespace vecto::renderer::detail
