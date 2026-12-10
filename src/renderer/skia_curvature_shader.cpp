#include "skia_curvature_shader.hpp"
#include "skia_curvature_program.hpp"
#include "skia_render_caches.hpp"
#include "../evaluation/curvature_analysis.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <array>
#include <bit>
#include <cstdio>
#include <list>

namespace vecto::renderer::detail {
namespace {
constexpr int kWidth = kCurvatureDataWidth;
constexpr std::size_t kBudget = std::size_t(64) << 20;
constexpr std::size_t kEntryBudget = std::size_t(16) << 20;

sk_sp<SkImage> data_image(const std::vector<float>& values) {
  const int height = int((values.size() + kWidth - 1) / kWidth);
  std::vector<std::uint8_t> bytes(std::size_t(kWidth) * std::size_t(height) * 4);
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto bits = std::bit_cast<std::uint32_t>(values[i]);
    for (unsigned c = 0; c < 4; ++c) bytes[i * 4 + c] = std::uint8_t(bits >> (c * 8));
  }
  return SkImages::RasterFromPixmapCopy(SkPixmap(
      SkImageInfo::Make(kWidth, height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType), bytes.data(), kWidth * 4));
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest))
               : SkShaders::Color(SK_ColorBLACK);
}
std::size_t image_bytes(const sk_sp<SkImage>& image) {
  return image ? std::size_t(image->width()) * std::size_t(image->height()) * 4 : 0;
}
struct Geometry final {
  std::vector<SkV4> edges, boxes, links;
  std::vector<float> flags;
  sk_sp<SkImage> tree, segments;
};
struct Entry final {
  std::weak_ptr<const core::curvature::Visibility> visibility;
  Geometry geometry;
  sk_sp<SkImage> endpoints, intervals;
  double spread{-1}, bias{-1};
  int sources{-1}, rays{}, bins{};
  GrRecordingContext* context{};
  std::size_t bytes{};
};
struct Cache final { std::list<Entry> entries; std::size_t bytes{}; };

Geometry upload(const core::curvature::Visibility& v, const CurvaturePrograms& programs) {
  Geometry result;
  if (programs.uniform_geometry) {
    result.edges.resize(programs.edges); result.flags.resize(programs.edges);
    result.boxes.resize(programs.nodes); result.links.resize(programs.nodes);
    for (std::size_t i = 0; i < v.edges.size(); ++i) {
      const auto& e = v.edges[i];
      result.edges[i] = {float(e.boundary.a.x), float(e.boundary.a.y), float(e.boundary.b.x), float(e.boundary.b.y)};
      result.flags[i] = e.source ? 1.F : 0.F;
    }
    for (std::size_t i = 0; i < v.nodes.size(); ++i) {
      const auto& n = v.nodes[i]; const auto& r = n.bounds;
      result.boxes[i] = {float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height)};
      result.links[i] = {float(n.escape), float(n.edge), n.leaf ? 1.F : 0.F, n.source ? 1.F : 0.F};
    }
  } else {
    std::vector<float> tree, segments;
    for (const auto& e : v.edges) segments.insert(segments.end(), {float(e.boundary.a.x), float(e.boundary.a.y),
        float(e.boundary.b.x), float(e.boundary.b.y), e.source ? 1.F : 0.F});
    for (const auto& n : v.nodes) {
      const auto& r = n.bounds;
      tree.insert(tree.end(), {float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height),
          float(n.escape), float(n.edge), n.leaf ? 1.F : 0.F, n.source ? 1.F : 0.F});
    }
    result.tree = data_image(tree); result.segments = data_image(segments);
  }
  return result;
}

void bind(SkRuntimeShaderBuilder& b, const Entry& entry, const core::CurvatureAnalysis& analysis,
          const core::CurvatureSettings& s, core::AffineTransform m, double band) {
  const auto& g = entry.geometry;
  b.child("tree") = raw(g.tree); b.child("segments") = raw(g.segments);
  b.child("endpointHits") = raw(entry.endpoints); b.child("intervalBlockers") = raw(entry.intervals);
  if (!g.edges.empty()) {
    b.uniform("edges").set(g.edges.data(), int(g.edges.size()));
    b.uniform("flags").set(g.flags.data(), int(g.flags.size()));
    b.uniform("boxes").set(g.boxes.data(), int(g.boxes.size()));
    b.uniform("links").set(g.links.data(), int(g.links.size()));
  }
  b.uniform("edgeCount") = int(analysis.visibility().edges.size());
  b.uniform("nodeCount") = int(analysis.visibility().nodes.size());
  const int count = s.spread == 0 ? 1 : analysis.rays();
  std::array<SkV2, core::curvature::kFinalRays> directions{};
  for (int i = 0; i < count; ++i) {
    const auto d = core::curvature::ray_direction(i, count, s.spread);
    directions[std::size_t(i)] = {float(d.x), float(d.y)};
  }
  b.uniform("directions").set(directions.data(), int(directions.size()));
  b.uniform("rayCount") = count; b.uniform("cacheBins") = entry.bins;
  b.uniform("useEndpoints") = entry.endpoints ? 1 : 0;
  b.uniform("mode") = int(s.mode); b.uniform("side") = int(s.side); b.uniform("sources") = int(s.occlusion_sources);
  b.uniform("distanceLimit") = float(s.occlusion_distance); b.uniform("bias") = float(std::max(s.bias, 1e-5));
  b.uniform("falloff") = float(s.falloff); b.uniform("threshold") = float(s.threshold);
  b.uniform("band") = float(std::max(band, 1e-9));
  b.uniform("strengths") = SkV2{float(s.concave_strength), float(s.convex_strength)};
  b.uniform("transformX") = SkV3{float(m.a), float(m.c), float(m.tx)};
  b.uniform("transformY") = SkV3{float(m.b), float(m.d), float(m.ty)};
}
sk_sp<SkImage> render_data(const sk_sp<SkRuntimeEffect>& effect, const Entry& entry,
    const core::CurvatureAnalysis& analysis, const core::CurvatureSettings& s, std::size_t texels) {
  auto* context = render_context();
  const auto height = (texels + kWidth - 1) / kWidth;
  if (!context || context->maxTextureSize() < kWidth || height > std::size_t(context->maxTextureSize())) return {};
  auto surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes,
      SkImageInfo::Make(kWidth, int(height), kRGBA_8888_SkColorType, kPremul_SkAlphaType));
  if (!surface) return {};
  SkRuntimeShaderBuilder builder(effect); bind(builder, entry, analysis, s, {}, 0.25);
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
  if (!paint.getShader()) return {};
  surface->getCanvas()->drawPaint(paint);
  return surface->makeImageSnapshot();
}
void prepare(Entry& entry, const CurvaturePrograms& programs, const core::CurvatureAnalysis& analysis,
             const core::CurvatureSettings& s) {
  const int rays = s.spread == 0 ? 1 : analysis.rays();
  const double bias = std::max(s.bias, 1e-5);
  if (entry.context == render_context() && entry.spread == s.spread && entry.bias == bias &&
      entry.sources == int(s.occlusion_sources) && entry.rays == rays) return;
  entry.endpoints.reset(); entry.intervals.reset(); entry.bins = 0;
  entry.spread = s.spread; entry.bias = bias; entry.sources = int(s.occlusion_sources); entry.rays = rays;
  entry.context = render_context();
  const auto samples = analysis.visibility().edges.size() * std::size_t(rays);
  if (render_context() && samples * 16 <= kEntryBudget) {
    entry.endpoints = render_data(programs.endpoints, entry, analysis, s, samples * 4);
    const auto available = std::min(kEntryBudget / (samples * 8),
        std::size_t(render_context()->maxTextureSize()) * kWidth / (samples * 2));
    entry.bins = int(std::bit_floor(std::min(std::size_t(256), available)));
    if (entry.bins > 0) entry.intervals = render_data(programs.intervals, entry, analysis, s,
        samples * std::size_t(entry.bins) * 2);
    if (!entry.intervals) entry.bins = 0;
  }
  entry.bytes = image_bytes(entry.geometry.tree) + image_bytes(entry.geometry.segments) +
      image_bytes(entry.endpoints) + image_bytes(entry.intervals);
}
}  // namespace

sk_sp<SkShader> curvature_lobes_shader(const core::CurvatureAnalysis& analysis, const core::CurvatureSettings& s,
                                     core::AffineTransform mapping, double band) {
  const auto programs = curvature_programs(analysis.visibility().edges.size(), analysis.visibility().nodes.size());
  if (!programs) return {};
  auto& cache = render_caches().get<Cache>();
  auto found = std::find_if(cache.entries.begin(), cache.entries.end(), [&](const Entry& e) {
    return e.visibility.lock() == analysis.visibility_pointer();
  });
  if (found == cache.entries.end()) {
    Entry entry; entry.visibility = analysis.visibility_pointer(); entry.geometry = upload(analysis.visibility(), *programs);
    cache.entries.push_front(std::move(entry));
  } else cache.entries.splice(cache.entries.begin(), cache.entries, found);
  auto& entry = cache.entries.front();
  cache.bytes -= entry.bytes;
  prepare(entry, *programs, analysis, s);
  cache.bytes += entry.bytes;
  SkRuntimeShaderBuilder builder(programs->shade); bind(builder, entry, analysis, s, mapping, band);
  auto result = builder.makeShader();
  while (!cache.entries.empty() && (cache.bytes > kBudget || cache.entries.size() > 8)) {
    cache.bytes -= cache.entries.back().bytes; cache.entries.pop_back();
  }
  return result;
}

sk_sp<SkShader> curvature_ramp_shader(sk_sp<SkShader> lobes, core::CurvatureRampMapping mapping) {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader lobes; uniform int signedMapping;
      half4 main(float2 p) {
        float2 ao = lobes.eval(p).rg;
        return half4(signedMapping != 0 ? 0.5 + 0.5 * (ao.y - ao.x) : max(ao.x, ao.y), 0, 0, 1);
      })"));
    if (!result.effect) std::fprintf(stderr, "Curvature ramp shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!effect || !lobes) return {};
  SkRuntimeShaderBuilder builder(effect); builder.child("lobes") = std::move(lobes);
  builder.uniform("signedMapping") = mapping == core::CurvatureRampMapping::signed_lobes ? 1 : 0;
  return builder.makeShader();
}
}  // namespace vecto::renderer::detail
