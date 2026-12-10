#include "skia_speed_lines.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkM44.h"
#include "include/core/SkImage.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {
// edge = (signed distance from the centerline, half width), both in device
// pixels; flags.x (cap) fades blunt ends and flags.y marks lines that take
// their color from the input. shade = (along, feather in device pixels,
// Gradient, line opacity); rough = (noise coordinate, Roughness amplitude in
// device pixels, rest seed, Boil seed). End Color, Fade and Boil are uniforms.
struct Float4 { float x, y, z, w; };
struct Vertex { SkPoint position, edge, anchor, flags; SkColor4f color; Float4 shade, rough; };
constexpr std::size_t kMeshVertices = 3 * 65536;

sk_sp<SkMeshSpecification> specification() {
  static const auto value = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {
      {A::Type::kFloat2, offsetof(Vertex, position), SkString("xy")},
      {A::Type::kFloat2, offsetof(Vertex, edge), SkString("edge")},
      {A::Type::kFloat2, offsetof(Vertex, anchor), SkString("anchor")},
      {A::Type::kFloat2, offsetof(Vertex, flags), SkString("flags")},
      {A::Type::kFloat4, offsetof(Vertex, color), SkString("rgba")},
      {A::Type::kFloat4, offsetof(Vertex, shade), SkString("shade")},
      {A::Type::kFloat4, offsetof(Vertex, rough), SkString("rough")}};
    // Skia allows five varyings besides position: anchor and flags share one.
    const V varyings[] = {{V::Type::kFloat2, SkString("edge")}, {V::Type::kFloat4, SkString("anchor_flags")},
                          {V::Type::kFloat4, SkString("rgba")}, {V::Type::kFloat4, SkString("shade")},
                          {V::Type::kFloat4, SkString("rough")}};
    // Untagged identity convention (see skia_float_mesh.cpp): working values pass through.
    auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings,
      SkString(R"(Varyings main(const in Attributes a) {
        Varyings v; v.position=a.xy; v.edge=a.edge; v.anchor_flags=float4(a.anchor, a.flags); v.rgba=a.rgba;
        v.shade=a.shade; v.rough=a.rough; return v;
      })"), SkString((std::string(kLightAlphaSksl) + R"(uniform shader source;
      uniform float4 end_color;
      uniform float2 fade;
      uniform float boil;
      float hash(float p) { p = fract(p * 0.1031); p *= p + 33.33; p *= p + p; return fract(p); }
      // Smooth value noise in -1..1 with lattice spacing 1.
      float noise(float x, float seed) {
        float i = floor(x), f = x - i;
        float a = hash(i + seed), b = hash(i + 1 + seed);
        return 2 * mix(a, b, f * f * (3 - 2 * f)) - 1;
      }
      float edge_noise(float4 r, float side) {
        float rest = noise(r.x, r.z + side), boiled = noise(r.x, r.w + side);
        return mix(rest, boiled, boil);
      }
      float2 main(const in Varyings v, out half4 color) {
        float x = v.edge.x;
        float h = v.edge.y;
        // Roughness moves each edge on its own noise, per pixel.
        float left = h, right = h;
        if (v.rough.y > 0) {
          left = max(h + v.rough.y * edge_noise(v.rough, 0), 0);
          right = max(h + v.rough.y * edge_noise(v.rough, 517.3), 0);
        }
        float side = x >= 0 ? left : right;
        // One-pixel box coverage, widened to a smooth ramp by Softness.
        float ramp = clamp((max(side, 0.5) - abs(x)) / max(v.shade.y, 1) + 0.5, 0, 1);
        ramp = mix(ramp, ramp * ramp * (3 - 2 * ramp), clamp(v.shade.y - 1, 0, 1));
        float coverage = ramp * min(left + right, 1) * clamp(v.anchor_flags.z, 0, 1);
        float3 rgb = v.rgba.rgb;
        if (v.anchor_flags.w > 0.5) {
          float4 s = float4(source.eval(v.anchor_flags.xy));
          rgb = lightStraight(s, 0.0001);
        }
        float t = clamp(v.shade.x, 0, 1);
        float k = v.shade.z * t;
        rgb = mix(rgb, end_color.rgb, k);
        float alpha = mix(v.rgba.a, end_color.a, k) * v.shade.w * coverage;
        if (fade.x > 0) alpha *= smoothstep(0, fade.x, t);
        if (fade.y > 0) alpha *= smoothstep(0, fade.y, 1 - t);
        color = half4(half3(rgb * alpha), half(alpha));
        return v.position;
      })").c_str()), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification) {
      std::fprintf(stderr, "Speed Lines mesh: %s\n", result.error.c_str());
      return sk_sp<SkMeshSpecification>{};
    }
    return result.specification;
  }();
  return value;
}

void add_polygon(SkPathBuilder& builder, std::span<const core::Point> points) {
  if (points.empty()) return;
  builder.moveTo(float(points.front().x), float(points.front().y));
  for (std::size_t i = 1; i < points.size(); ++i) builder.lineTo(float(points[i].x), float(points[i].y));
  builder.close();
}

// Triangulates every line as a strip of quads grown by one device pixel on each
// side (and past blunt ends), carrying the distances the fragment stage turns
// into exact coverage.
class MeshBuilder final {
public:
  MeshBuilder(SkCanvas& canvas, double scale, sk_sp<SkShader> source, bool sample, SkColor4f end_color, SkV2 fade,
              float boil, double roughness_scale)
      : canvas_(canvas), scale_(scale), source_(std::move(source)), sample_(sample),
        noise_scale_(1. / std::max(roughness_scale, 1e-9)) {
    if (const auto spec = specification()) {
      auto data = SkData::MakeZeroInitialized(spec->uniformSize());
      auto* bytes = static_cast<std::byte*>(data->writable_data());
      if (const auto* u = spec->findUniform("end_color")) std::memcpy(bytes + u->offset, &end_color, sizeof(float) * 4);
      if (const auto* u = spec->findUniform("fade")) std::memcpy(bytes + u->offset, &fade, sizeof(float) * 2);
      if (const auto* u = spec->findUniform("boil")) std::memcpy(bytes + u->offset, &boil, sizeof(float));
      uniforms_ = std::move(data);
    }
  }
  void line(const geometry::SpeedLinesGeometry& g, const geometry::SpeedLine& line, SkColor4f color,
            double bounds_x, double bounds_y) {
    if (line.count < 2) return;
    const auto* v = g.vertices.data() + line.first;
    const std::size_t n = line.count;
    // Softness widens the rows past the edge so the ramp fades out completely.
    const double feather = line.softness * scale_;
    const double grow_px = std::max(1., feather * .5 + .5), aa = grow_px / scale_;
    const Float4 shade_base{0.F, float(feather), float(line.gradient), float(line.opacity)};
    if (line.opacity <= 0) return;
    const SkPoint anchor{float((line.start.x - bounds_x) * scale_), float((line.start.y - bounds_y) * scale_)};
    points_.clear();
    // Normals from neighbouring vertices; blunt ends gain a one-pixel cap row.
    const auto normal = [&](std::size_t i) {
      const auto& a = v[i == 0 ? 0 : i - 1].point;
      const auto& b = v[std::min(i + 1, n - 1)].point;
      const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
      return l > 0 ? core::Point{-dy / l, dx / l} : core::Point{0., 0.};
    };
    const float sampled = sample_ && !line.paper ? 1.F : 0.F;
    const auto row = [&](const geometry::SpeedLineVertex& vertex, core::Point p, core::Point nrm, float cap) {
      const double hp = vertex.half_width * scale_;
      // Rows also cover the widest Roughness excursion.
      const double grow = vertex.half_width + vertex.roughness + aa, grow_dev = (vertex.roughness * scale_) + grow_px;
      const SkPoint left{float(p.x + nrm.x * grow), float(p.y + nrm.y * grow)};
      const SkPoint right{float(p.x - nrm.x * grow), float(p.y - nrm.y * grow)};
      auto shade = shade_base;
      shade.x = float(vertex.along);
      const Float4 rough{float(vertex.distance * noise_scale_), float(vertex.roughness * scale_),
                         float(line.noise_seed), float(line.noise_seed_boil)};
      points_.push_back({left, {float(hp + grow_dev), float(hp)}, anchor, {cap, sampled}, color, shade, rough});
      points_.push_back({right, {float(-hp - grow_dev), float(hp)}, anchor, {cap, sampled}, color, shade, rough});
    };
    const auto tangent = [&](std::size_t i) { const auto nr = normal(i); return core::Point{nr.y, -nr.x}; };
    if (v[0].half_width > 1e-9) {
      const auto t = tangent(0);
      row(v[0], {v[0].point.x - t.x * aa, v[0].point.y - t.y * aa}, normal(0), 0.F);
    }
    for (std::size_t i = 0; i < n; ++i) row(v[i], v[i].point, normal(i), 1.F);
    if (v[n - 1].half_width > 1e-9) {
      const auto t = tangent(n - 1);
      row(v[n - 1], {v[n - 1].point.x + t.x * aa, v[n - 1].point.y + t.y * aa}, normal(n - 1), 0.F);
    }
    const std::size_t rows = points_.size() / 2;
    if (vertices_.size() + (rows - 1) * 6 > kMeshVertices) flush();
    for (std::size_t r = 0; r + 1 < rows; ++r) {
      const auto& l0 = points_[2 * r]; const auto& r0 = points_[2 * r + 1];
      const auto& l1 = points_[2 * r + 2]; const auto& r1 = points_[2 * r + 3];
      for (const auto* p : {&l0, &r0, &l1, &r0, &r1, &l1}) {
        vertices_.push_back(*p);
        bounds_.fLeft = std::min(bounds_.fLeft, p->position.fX); bounds_.fRight = std::max(bounds_.fRight, p->position.fX);
        bounds_.fTop = std::min(bounds_.fTop, p->position.fY); bounds_.fBottom = std::max(bounds_.fBottom, p->position.fY);
      }
    }
  }
  bool flush() {
    if (vertices_.empty()) return true;
    const auto spec = specification();
    if (!spec) return false;
    auto buffer = SkMeshes::MakeVertexBuffer(vertices_.data(), vertices_.size() * sizeof(Vertex));
    SkMesh::ChildPtr children[] = {source_};
    auto result = SkMesh::Make(spec, SkMesh::Mode::kTriangles, buffer, vertices_.size(), 0, uniforms_, children, bounds_);
    vertices_.clear();
    bounds_ = empty_bounds();
    if (!result.mesh.isValid()) {
      std::fprintf(stderr, "Speed Lines mesh: %s\n", result.error.c_str());
      return false;
    }
    SkPaint paint;
    canvas_.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
    ++draws;
    return true;
  }
  std::size_t draws{};

private:
  static SkRect empty_bounds() { return {1e30F, 1e30F, -1e30F, -1e30F}; }
  SkCanvas& canvas_;
  double scale_;
  sk_sp<SkShader> source_;
  bool sample_;
  sk_sp<const SkData> uniforms_;
  double noise_scale_;
  std::vector<Vertex> vertices_, points_;
  SkRect bounds_{empty_bounds()};
};
} // namespace

bool draw_speed_lines_stage(SkSurface& surface, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  auto* canvas = surface.getCanvas();
  const auto& settings = effect.speed_lines;
  const bool lines_only = effect.blend_mode != core::BlendMode::normal ||
      settings.placement == core::SpeedLinesPlacement::lines_only;
  const bool behind = !lines_only && settings.placement == core::SpeedLinesPlacement::behind;
  if (!lines_only && !behind && input) canvas->drawImage(input, 0, 0);
  const auto* g = effect.speed_lines_geometry.geometry.get();
  if (g) {
    canvas->save();
    canvas->scale(float(scale), float(scale));
    canvas->translate(float(-bounds.x), float(-bounds.y));
    const auto fill = [&](const SkPath& path, core::Color color, double opacity) {
      SkPaint paint;
      paint.setAntiAlias(artwork_antialias());
      auto c = working_color(color);
      c.fA *= float(opacity);
      paint.setColor4f(c, nullptr);
      canvas->drawPath(path, paint);
      ++metrics.draw_calls;
    };
    if (!g->outside_fill.empty()) {
      SkPathBuilder builder(SkPathFillType::kEvenOdd);
      add_polygon(builder, g->outside_fill);
      const double pad = 2. / scale;
      builder.addRect(SkRect::MakeXYWH(float(bounds.x - pad), float(bounds.y - pad), float(bounds.width + 2 * pad),
                                       float(bounds.height + 2 * pad)));
      fill(builder.detach(), settings.color, g->fill_opacity);
    }
    if (!g->paper_fill.empty()) {
      SkPathBuilder builder;
      add_polygon(builder, g->paper_fill);
      fill(builder.detach(), settings.paper_color, g->paper_opacity);
    }
    // Input colors sample the unmodified stage input at each line's start.
    sk_sp<SkShader> source = input ? input->makeShader(SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
    const bool sample = settings.sample_input_color && source;
    if (!source) source = SkShaders::Color(SK_ColorTRANSPARENT);
    MeshBuilder mesh(*canvas, scale, source, sample, working_color(settings.end_color),
                     {float(g->fade_start), float(g->fade_end)}, float(g->noise_boil), settings.roughness_scale);
    const auto line_color = working_color(settings.color), paper_color = working_color(settings.paper_color);
    for (const auto& line : g->lines)
      mesh.line(*g, line, line.paper ? paper_color : line_color, bounds.x, bounds.y);
    const bool ok = mesh.flush();
    metrics.draw_calls += mesh.draws;
    canvas->restore();
    if (!ok) return false;
  }
  if (behind && input) {
    SkPaint over;
    canvas->drawImage(input, 0, 0, SkSamplingOptions{}, &over);
  }
  return true;
}
} // namespace vecto::renderer::detail
