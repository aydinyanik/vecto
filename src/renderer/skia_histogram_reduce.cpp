#include "skia_histogram.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "vecto/core/paint_layer.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace vecto::renderer {
namespace {
sk_sp<SkRuntimeEffect> sample_program() {
  static const auto program = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
    uniform shader source; uniform shader analysisWeight;
    uniform float2 extent;
    uniform float2 grid;
    uniform float encoded;
    uniform float weighted;
    uniform int component;
    float encode(float c) {
      float a = abs(c);
      return sign(c) * (a <= .0031308 ? 12.92*a : 1.055*pow(a, 1.0/2.4)-.055);
    }
    float bin(float value) {
      if (value > 1) return 257;
      if (value < 0) return 256;
      return min(255.0, floor(clamp(value, 0.0, 1.0)*256.0));
    }
    half4 main(float2 p) {
      float2 cell = float2(mod(floor(p.x), grid.x), floor(p.y));
      // Encode and evaluate the Field once per sample, not once per sample/bin.
      float2 xy = floor((cell+.5)*extent/grid)+.5;
      float4 pixel = float4(source.eval(xy));
      // Zero-alpha light counts as content at its brightest channel.
      float a = clamp(lightWeight(pixel), 0.0, 1.0);
      if (p.x >= grid.x) {
        float w = a > 0 ? (weighted > .5 ? a : 1) : 0;
        w *= clamp(analysisWeight.eval(xy).r, 0, 1);
        return half4(bin(pixel.a), w, 0, 1);
      }
      float3 rgb = lightStraight(pixel);
      if (encoded > .5) rgb = float3(encode(rgb.r), encode(rgb.g), encode(rgb.b));
      if (component > 0) {
        rgb = clamp(rgb, 0, 1);
        float high = max(rgb.r, max(rgb.g, rgb.b)), low = min(rgb.r, min(rgb.g, rgb.b));
        rgb = float3(component == 1 ? dot(rgb, float3(.2126,.7152,.0722)) : (high > 0 ? (high-low)/high : 0));
      }
      // Integer bin IDs are exact in F16; storing encoded colors here would
      // round samples across bin boundaries before the counting pass.
      return half4(bin(rgb.r), bin(rgb.g), bin(rgb.b), 1);
    }
  )").c_str()));
    if (!compiled.effect) std::fprintf(stderr, "Histogram sample shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  return program;
}
sk_sp<SkRuntimeEffect> histogram_program() {
  static const auto program = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader samples;
    uniform float2 grid;
    // Below (256) and above (257) IDs also count in the clamped edge bin.
    float hit(float id, float bin) {
      return id == bin || (bin == 0 && id == 256) || (bin == 255 && id == 257) ? 1 : 0;
    }
    half4 main(float2 p) {
      float bin = floor(p.x);
      float4 counts = float4(0);
      for (int i = 0; i < 64; ++i) {
        float index = floor(p.y)*64 + float(i);
        if (index >= grid.x*grid.y) break;
        float2 cell = float2(mod(index, grid.x), floor(index/grid.x))+.5;
        float3 ids = float3(samples.eval(cell).rgb);
        float2 metadata = float2(samples.eval(cell+float2(grid.x,0)).rg);
        counts += float4(hit(ids.r, bin)*metadata.y, hit(ids.g, bin)*metadata.y,
                         hit(ids.b, bin)*metadata.y, hit(metadata.x, bin));
      }
      return half4(counts);
    }
  )"));
    if (!compiled.effect) std::fprintf(stderr, "Histogram reduction shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  return program;
}
sk_sp<SkRuntimeEffect> sum_program() {
  static const auto program = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader partial;
    uniform float rows;
    half4 main(float2 p) {
      float4 sum = float4(0);
      for (int i = 0; i < 64; ++i) {
        if (float(i) >= rows) break;
        sum += float4(partial.eval(float2(mod(p.x, 258.0), float(i)+.5)));
      }
      // Ganesh's portable renderable float format is F16. Split the total
      // into base-64 digits so all integer counts through 4096 stay exact.
      float4 high = floor(sum/64.0);
      return half4(p.x < 258.0 ? high : sum-high*64.0);
    }
  )"));
    if (!compiled.effect) std::fprintf(stderr, "Histogram sum shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  return program;
}
struct Readback {
  application::HistogramWork work;
  std::uint64_t samples{}, pixels{};
  bool has_range{};
};
// Runs once the GPU has finished; `pixels` is null if the read failed.
void complete_readback(void* opaque, std::unique_ptr<const SkImage::AsyncReadResult> pixels) {
  std::unique_ptr<Readback> read(static_cast<Readback*>(opaque));
  std::shared_ptr<application::HistogramResult> result;
  if (pixels && pixels->count() == 1) {
    const auto* mapped = static_cast<const char*>(pixels->data(0));
    result = std::make_shared<application::HistogramResult>();
    result->request = read->work.request; result->input_generation = read->work.input_generation;
    result->samples = read->samples; result->raster_pixels = read->pixels;
    result->approximate = read->samples < read->pixels;
    for (unsigned bin = 0; bin < 258; ++bin) {
      std::array<std::uint16_t, 4> high, low;
      std::memcpy(high.data(), mapped+bin*sizeof(high), sizeof(high));
      std::memcpy(low.data(), mapped+(258+bin)*sizeof(low), sizeof(low));
      for (unsigned channel = 0; channel < 4; ++channel) {
        const auto combined = core::paint_half_to_float(high[channel])*64.0F+core::paint_half_to_float(low[channel]);
        const double value = std::isfinite(combined) ? std::max(0.0F, combined) : 0;
        if (bin < 256) { result->bins[channel][bin] = value; result->weight[channel] += value; }
        else if (bin == 256) result->below[channel] = value;
        else result->above[channel] = value;
      }
    }
    if (read->has_range) {
      std::array<std::uint16_t, 4> range;
      std::memcpy(range.data(), mapped+516*sizeof(range), sizeof(range));
      if (core::paint_half_to_float(range[2]) > 0)
        result->analysis_range = {{core::paint_half_to_float(range[0]),core::paint_half_to_float(range[1])}};
    }
  }
  application::HistogramService::instance().complete(read->work, std::move(result));
}
}
sk_sp<SkSurface> histogram_surface(SkCanvas& canvas, const sk_sp<SkImage>& image,
    const application::HistogramRequest& request, SceneDrawMetrics& metrics, const sk_sp<SkShader>& weight) {
  if (!image || !sample_program() || !histogram_program() || !sum_program()) return {};
  const int side = std::clamp(int(std::sqrt(request.sample_budget)), 1, 64);
  const int nx = std::min(image->width(), side), ny = std::min(image->height(), side);
  const int sample_count = nx*ny, rows = (sample_count+63)/64;
  // Two jobs use < 0.4 MiB scratch. Only 4,128 bytes of F16 bin data leave
  // the GPU, with any backend row alignment accounted for by the transfer.
  const auto info = SkImageInfo::Make(258, rows, kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto sampled = canvas.makeSurface(info.makeWH(nx*2, ny));
  auto partial = canvas.makeSurface(info);
  // Keep both digits on one scanline, independent of the backend's Y origin.
  auto reduced = canvas.makeSurface(info.makeWH(516, 1));
  if (!sampled || !partial || !reduced) return {};
  metrics.effect_surface_allocations += 3;
  SkRuntimeShaderBuilder samples(sample_program());
  samples.child("source") = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  samples.child("analysisWeight") = weight ? weight : SkShaders::Color(SK_ColorWHITE);
  samples.uniform("extent") = SkV2{float(image->width()), float(image->height())};
  samples.uniform("grid") = SkV2{float(nx), float(ny)};
  samples.uniform("encoded") = request.domain != application::HistogramDomain::linear_srgb ? 1.0F : 0.0F;
  samples.uniform("weighted") = request.coverage_weighted ? 1.0F : 0.0F;
  samples.uniform("component") = request.domain == application::HistogramDomain::luminosity ? 1 :
      request.domain == application::HistogramDomain::saturation ? 2 : 0;
  auto shader = samples.makeShader();
  if (!shader) return {};
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
  sampled->getCanvas()->drawPaint(paint);
  SkRuntimeShaderBuilder bins(histogram_program());
  bins.child("samples") = sampled->makeImageSnapshot()->makeRawShader(
      SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  bins.uniform("grid") = SkV2{float(nx), float(ny)};
  shader = bins.makeShader(); if (!shader) return {};
  paint.setShader(std::move(shader));
  partial->getCanvas()->drawPaint(paint);
  SkRuntimeShaderBuilder sum(sum_program());
  sum.child("partial") = partial->makeImageSnapshot()->makeRawShader(
      SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  sum.uniform("rows") = float(rows); shader = sum.makeShader(); if (!shader) return {};
  paint.setShader(std::move(shader));
  reduced->getCanvas()->drawPaint(paint);
  metrics.draw_calls += 3;
  return reduced;
}
void reduce_histogram(SkCanvas& canvas, const sk_sp<SkImage>& image,
    const application::HistogramWork& work, SceneDrawMetrics& metrics,
    const sk_sp<SkShader>& weight, const sk_sp<SkImage>& range) {
  const auto fail = [&] { application::HistogramService::instance().complete(work, {}); };
  auto reduced = histogram_surface(canvas, image, work.request, metrics, weight);
  if (!reduced) { fail(); return; }
  if (range) {
    auto packed = canvas.makeSurface(reduced->imageInfo().makeWH(517,1));
    if (!packed) { fail(); return; }
    SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
    packed->getCanvas()->drawImage(reduced->makeImageSnapshot(),0,0,SkSamplingOptions{},&copy);
    packed->getCanvas()->drawImage(range,516,0,SkSamplingOptions{},&copy);
    reduced = std::move(packed); ++metrics.effect_surface_allocations; metrics.draw_calls += 2;
  }
  const int side = std::clamp(int(std::sqrt(work.request.sample_budget)), 1, 64);
  const int samples = std::min(image->width(), side) * std::min(image->height(), side);
  auto* context = GrAsDirectContext(reduced->recordingContext());
  if (!context || context->abandoned()) { fail(); return; }
  ++metrics.gpu_readbacks;
  // Reading the surface at its own size, origin and colour space needs no conversion
  // pass. Skia transfers through a mapped buffer and calls back once the GPU finishes,
  // without blocking the frame; it reads synchronously only if it cannot allocate
  // that transfer buffer.
  reduced->asyncRescaleAndReadPixels(reduced->imageInfo(), SkIRect::MakeWH(reduced->width(), 1),
      SkSurface::RescaleGamma::kSrc, SkSurface::RescaleMode::kNearest, complete_readback,
      new Readback{work, std::uint64_t(samples), std::uint64_t(image->width())*image->height(), bool(range)});
}
} // namespace vecto::renderer
