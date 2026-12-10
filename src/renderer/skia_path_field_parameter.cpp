#include "skia_path_field_parameter.hpp"

#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// Flood texels are addressed exactly in F16, which holds integers up to 2048.
constexpr double kMaximumDimension = 2047.0;
constexpr double kFinalPixelBudget = 4.0 * 1024.0 * 1024.0;
constexpr double kInteractivePixelBudget = 2.0 * 1024.0 * 1024.0;
constexpr std::size_t kCacheBudgetBytes = 128U * 1024U * 1024U;

// Seed texels hold their own address and the exact nearest point's offset from their centre.
// Address and offset stay in separate channels so F16 keeps both exact; alpha stays in
// [.5,1] for a seed and zero marks an empty texel.
constexpr const char* kSeedFragment = R"(
  float2 main(const in Varyings v, out half4 color) {
    float2 d=v.ends.zw-v.ends.xy; float squared=dot(d,d);
    float t=squared>0 ? clamp(dot(v.position-v.ends.xy,d)/squared,0,1) : 0;
    float2 address=floor(v.position);
    float2 offset=clamp(v.ends.xy+d*t-(address+.5),float2(-2),float2(2));
    color=half4(address/2048,.5+offset.x/4,.75+offset.y/8);
    return v.position;
  })";
// Attribute texels sit at the same address: the tangent and the arc length across two channels.
// Alpha's upper half flags a texel past its piece's end, where the nearest point is a corner or
// a curve end and must not slide along the tangent (see `slide` in the parameter shader).
constexpr const char* kAttributeFragment = R"(
  float2 main(const in Varyings v, out half4 color) {
    float2 d=v.ends.zw-v.ends.xy; float squared=dot(d,d);
    float raw=squared>0 ? dot(v.position-v.ends.xy,d)/squared : 0;
    float t=clamp(raw,0,1);
    float2 tangent=normalize(mix(v.tangents.xy,v.tangents.zw,t)+d*1e-6);
    float along=mix(v.along.x,v.along.y,t)*1024;
    float coarse=floor(along);
    color=half4(tangent*.5+.5,coarse/1024,(raw<=0 || raw>=1 ? .75 : .5)+(along-coarse)*.25);
    return v.position;
  })";

struct Vertex final {
  SkPoint position;
  float ends[4];
  float tangents[4];
  float along[2];
};
sk_sp<SkMeshSpecification> mesh_specification(const char* fragment) {
  using A = SkMeshSpecification::Attribute;
  using V = SkMeshSpecification::Varying;
  const A attributes[] = {
      {A::Type::kFloat2, offsetof(Vertex, position), SkString("xy")},
      {A::Type::kFloat4, offsetof(Vertex, ends), SkString("ends")},
      {A::Type::kFloat4, offsetof(Vertex, tangents), SkString("tangents")},
      {A::Type::kFloat2, offsetof(Vertex, along), SkString("along")}};
  const V varyings[] = {{V::Type::kFloat4, SkString("ends")}, {V::Type::kFloat4, SkString("tangents")},
                        {V::Type::kFloat2, SkString("along")}};
  auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings,
      SkString(R"(Varyings main(const in Attributes a) {
        Varyings v; v.position=a.xy; v.ends=a.ends; v.tangents=a.tangents; v.along=a.along; return v;
      })"), SkString(fragment), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
  if (!result.specification) std::fprintf(stderr, "Path Field mesh: %s\n", result.error.c_str());
  return result.specification;
}
sk_sp<SkRuntimeEffect> compile(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Path Field shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}

struct Flood final {
  std::shared_ptr<const core::EvaluatedPathFieldProgram> program;
  core::Rect field_bounds{};
  double requested_scale{}, pixel_budget{};
  double scale{};  // flood texels per owner unit
  core::Rect domain{};
  sk_sp<SkImage> seeds, attributes, regions;  // seeds empty: no curve reaches the raster
  std::size_t bytes{};
};
struct Cache final {
  std::array<Flood, 4> entries;
  std::size_t next{}, bytes{};
};

core::Rect inflated(core::Rect rect, double by) noexcept {
  return {rect.x - by, rect.y - by, rect.width + 2 * by, rect.height + 2 * by};
}
bool same_program(Flood& entry, const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program) {
  if (!entry.program) return false;
  if (entry.program == program) return true;
  // Unchanged geometry re-evaluated: adopt the new pointer so the next lookup is immediate.
  if (*entry.program != *program) return false;
  entry.program = program;
  return true;
}
core::AffineTransform owner_to_flood(const Flood& flood) noexcept {
  return {flood.scale, 0, 0, flood.scale, -flood.domain.x * flood.scale, -flood.domain.y * flood.scale};
}

// Every piece as a thin quad one texel past the curve on each side, so each touched texel can
// find its exact nearest point on that piece.
std::vector<Vertex> seed_vertices(const core::EvaluatedPathFieldProgram& program,
    const core::AffineTransform& world_to_flood, int width, int height) {
  std::vector<Vertex> vertices;
  vertices.reserve(program.pieces.size() * 6);
  const float along_scale = program.total_length > 0 ? float(1.0 / program.total_length) : 0.f;
  for (const auto& piece : program.pieces) {
    const auto a = core::transform_point(world_to_flood, piece.start);
    const auto b = core::transform_point(world_to_flood, piece.end);
    if (std::max(a.x, b.x) < -2 || std::min(a.x, b.x) > width + 2 ||
        std::max(a.y, b.y) < -2 || std::min(a.y, b.y) > height + 2) continue;
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    const double ux = length > 0 ? (b.x - a.x) / length : 1, uy = length > 0 ? (b.y - a.y) / length : 0;
    const auto corner = [&](core::Point from, double along, double across) {
      return SkPoint::Make(float(from.x + ux * along - uy * across), float(from.y + uy * along + ux * across));
    };
    const std::array<SkPoint, 4> quad{corner(a, -1, -1), corner(b, 1, -1), corner(b, 1, 1), corner(a, -1, 1)};
    for (const int index : {0, 1, 2, 0, 2, 3})
      vertices.push_back({quad[index], {float(a.x), float(a.y), float(b.x), float(b.y)},
          {float(piece.start_tangent.x), float(piece.start_tangent.y), float(piece.end_tangent.x), float(piece.end_tangent.y)},
          {float(piece.start_length) * along_scale, float(piece.end_length) * along_scale}});
  }
  return vertices;
}

// The seeds of both planes through one flood reaching `reach` texels. Distances compare in world
// units through `metric`, so a nonuniform owner scale cannot pick the wrong nearest point.
sk_sp<SkImage> flood_seeds(SkSurface& target, const sk_sp<SkSurface>& seeded, const core::AffineTransform& metric,
    int width, int height, double reach, SceneDrawMetrics& metrics) {
  static const auto runtime = compile(R"(
    uniform shader seeds; uniform float jump; uniform float2 extent; uniform float4 metric;
    float2 position(float4 seed) {
      return floor(seed.rg*2048+.5)+.5+float2(seed.b-.5,(seed.a-.75)*2)*4;
    }
    float world(float2 v) {
      float2 w=float2(metric.x*v.x+metric.z*v.y,metric.y*v.x+metric.w*v.y);
      return dot(w,w);
    }
    float4 main(float2 p) {
      float4 best=seeds.eval(p);
      float d=best.a>0 ? world(position(best)-p) : 1e30;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 q=p+float2(x,y)*jump;
        if(q.x<0 || q.y<0 || q.x>=extent.x || q.y>=extent.y) continue;
        float4 candidate=seeds.eval(q);
        if(candidate.a<=0) continue;
        float distance=world(position(candidate)-p);
        if(distance<d) {d=distance;best=candidate;}
      }
      return best;
    }
  )");
  auto scratch = target.makeSurface(working_info(width, height));
  if (!runtime || !scratch) return nullptr;
  ++metrics.effect_surface_allocations;
  // Nothing past Radius is read, so the flood starts at Radius rather than at the image's size.
  int jump = 1;
  while (jump < reach && jump < std::max(width, height)) jump *= 2;
  auto current = seeded;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  const auto pass = [&](int step) {
    SkRuntimeShaderBuilder flood(runtime);
    flood.uniform("jump") = float(step);
    flood.uniform("extent") = SkV2{float(width), float(height)};
    flood.uniform("metric") = SkV4{float(metric.a), float(metric.b), float(metric.c), float(metric.d)};
    flood.child("seeds") = current->makeImageSnapshot()->makeRawShader(
        SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
    paint.setShader(flood.makeShader());
    scratch->getCanvas()->drawPaint(paint);
    ++metrics.draw_calls;
    std::swap(current, scratch);
  };
  for (; jump >= 1; jump /= 2) pass(jump);
  // One more unit step repairs the flood's rare mistakes where two curves nearly tie.
  pass(1);
  return current->makeImageSnapshot();
}

void flood_program(SkSurface& target, Flood& flood, SceneDrawMetrics& metrics) {
  static const auto seed_mesh = mesh_specification(kSeedFragment);
  static const auto attribute_mesh = mesh_specification(kAttributeFragment);
  const auto& program = *flood.program;
  const auto to_owner = core::inverse(program.owner_to_world);
  if (!seed_mesh || !attribute_mesh || !to_owner || program.pieces.empty()) return;
  const auto world_to_flood = core::compose(owner_to_flood(flood), *to_owner);
  const int width = std::max(1, int(std::ceil(flood.domain.width * flood.scale)));
  const int height = std::max(1, int(std::ceil(flood.domain.height * flood.scale)));
  auto vertices = seed_vertices(program, world_to_flood, width, height);
  // Inside a Closed Influence no curve need reach the raster for its fill to read 100%.
  const bool influence_fill = program.data.output == core::PathFieldOutput::influence && !program.regions.empty();
  if (vertices.empty() && !influence_fill) return;
  auto seeded = target.makeSurface(working_info(width, height));
  auto attributes = target.makeSurface(working_info(width, height));
  if (!seeded || !attributes) {
    std::fprintf(stderr, "Path Field surfaces unavailable (%d x %d).\n", width, height);
    return;
  }
  metrics.effect_surface_allocations += 2;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(width) * std::size_t(height) * 8);
  seeded->getCanvas()->clear(SK_ColorTRANSPARENT);
  attributes->getCanvas()->clear(SK_ColorTRANSPARENT);
  auto buffer = vertices.empty() ? nullptr : SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
  const auto bounds = SkRect::MakeWH(float(width), float(height));
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  const auto draw = [&](SkSurface& surface, const sk_sp<SkMeshSpecification>& specification) {
    auto made = SkMesh::Make(specification, SkMesh::Mode::kTriangles, buffer, vertices.size(), 0, nullptr, {}, bounds);
    if (!made.mesh.isValid()) return false;
    surface.getCanvas()->drawMesh(made.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
    ++metrics.draw_calls;
    return true;
  };
  if (!vertices.empty() && (!draw(*seeded, seed_mesh) || !draw(*attributes, attribute_mesh))) return;
  // Flood texels to world vectors: the distance metric.
  const auto metric = core::compose(program.owner_to_world, core::AffineTransform{1 / flood.scale, 0, 0, 1 / flood.scale, 0, 0});
  const double units_per_world = std::max(std::hypot(world_to_flood.a, world_to_flood.b),
                                          std::hypot(world_to_flood.c, world_to_flood.d));
  flood.seeds = flood_seeds(target, seeded, metric, width, height, program.radius * units_per_world, metrics);
  flood.attributes = attributes->makeImageSnapshot();
  flood.bytes = std::size_t(width) * std::size_t(height) * 16;
  if (!program.regions.empty()) {
    auto regions = target.makeSurface(SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kPremul_SkAlphaType));
    if (regions) {
      SkPathBuilder builder(program.fill_rule == core::FillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
      for (const auto& polygon : program.regions) {
        for (std::size_t i = 0; i < polygon.size(); ++i) {
          const auto point = core::transform_point(world_to_flood, polygon[i]);
          if (i == 0) builder.moveTo(float(point.x), float(point.y));
          else builder.lineTo(float(point.x), float(point.y));
        }
        builder.close();
      }
      SkPaint fill;
      fill.setColor(SK_ColorWHITE);
      regions->getCanvas()->clear(SK_ColorTRANSPARENT);
      regions->getCanvas()->drawPath(builder.detach(), fill);
      ++metrics.draw_calls;
      flood.regions = regions->makeImageSnapshot();
      flood.bytes += std::size_t(width) * std::size_t(height) * 4;
    }
  }
}

void prepare_flood(SkSurface& target, const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program,
    core::Rect field_bounds, double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  auto& cache = render_caches().get<Cache>();
  const double budget = quality == core::EvaluationQuality::final ? kFinalPixelBudget : kInteractivePixelBudget;
  const double requested = raster_scale;
  for (auto& entry : cache.entries)
    if (entry.field_bounds == field_bounds && entry.requested_scale == requested && entry.pixel_budget == budget &&
        same_program(entry, program)) return;
  const auto to_owner = core::inverse(program->owner_to_world);
  if (!to_owner) return;
  // Everything a raster pixel can read lies within Radius of the raster, and only curve within
  // Radius of it matters, so the flood covers just their overlap.
  double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
  for (const auto& piece : program->pieces)
    for (const auto point : {piece.start, piece.end}) {
      const auto owner = core::transform_point(*to_owner, point);
      left = std::min(left, owner.x); right = std::max(right, owner.x);
      top = std::min(top, owner.y); bottom = std::max(bottom, owner.y);
    }
  // Radius is world units; the flood domain is owner units.
  const double reach = program->radius * std::max(std::hypot(to_owner->a, to_owner->b), std::hypot(to_owner->c, to_owner->d));
  const auto around_raster = inflated(field_bounds, reach);
  const double x0 = std::max(left - reach, around_raster.x), y0 = std::max(top - reach, around_raster.y);
  const double x1 = std::min(right + reach, around_raster.x + around_raster.width);
  const double y1 = std::min(bottom + reach, around_raster.y + around_raster.height);

  auto& slot = cache.entries[cache.next];
  cache.next = (cache.next + 1) % cache.entries.size();
  cache.bytes -= slot.bytes;
  slot = {};
  slot.program = program;
  slot.field_bounds = field_bounds;
  slot.requested_scale = requested;
  slot.pixel_budget = budget;
  if (!(x1 > x0) || !(y1 > y0) || program->pieces.empty()) return;  // no curve reaches this raster
  slot.domain = {x0, y0, x1 - x0, y1 - y0};
  slot.scale = std::min({raster_scale, std::sqrt(budget / (slot.domain.width * slot.domain.height)),
                         kMaximumDimension / slot.domain.width, kMaximumDimension / slot.domain.height});
  flood_program(target, slot, metrics);
  cache.bytes += slot.bytes;
  // Bounded: the oldest retained floods go first, and the one just built always stays.
  for (std::size_t offset = 0; cache.bytes > kCacheBudgetBytes && offset < cache.entries.size(); ++offset) {
    auto& oldest = cache.entries[(cache.next + offset) % cache.entries.size()];
    if (&oldest == &slot || !oldest.program) continue;
    cache.bytes -= oldest.bytes;
    oldest = {};
  }
}
}  // namespace

void prepare_path_field_program(SkSurface& target, const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program,
    core::Rect field_bounds, double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  if (program) prepare_flood(target, program, field_bounds, raster_scale, quality, metrics);
}

namespace {
// A Path can also sit in another source's driven parameters.
void prepare_program_floods(SkSurface& target, const core::EvaluatedFieldPassProgram& program,
    double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  for (const auto& source : program.procedurals) {
    if (source.path) prepare_flood(target, source.path, program.bounds, raster_scale, quality, metrics);
    for (const auto& parameter : source.parameters)
      prepare_program_floods(target, *parameter.program, raster_scale, quality, metrics);
  }
}
}  // namespace

void prepare_path_field_parameters(SkSurface& target, const core::EvaluatedEffect& effect,
    double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  for (const auto& map : effect.parameter_maps)
    if (map.pass_program) prepare_program_floods(target, *map.pass_program, raster_scale, quality, metrics);
}

namespace {
constexpr const char* kSignalSource = R"(
    uniform shader seeds; uniform shader attributes; uniform shader regions;
    uniform float4 toFlood;   // FX pixels to flood texels: scale, offset
    uniform float4 toWorld;   // flood texels to world vectors
    uniform float4 fromWorld; // world vectors to flood texels
    uniform float texelWorld; // one flood texel in world units, at most
    uniform float4 toSpace;   // world vectors to the output space
    uniform float3 positionX; uniform float3 positionY;  // flood texels to the output space
    uniform int outMode; uniform int component;
    uniform float total; uniform float alongLow; uniform float alongSpan;
    uniform float inLow; uniform float inSpan;
    uniform int channel;
    float2 mul(float4 m, float2 v) { return float2(m.x*v.x+m.z*v.y, m.y*v.x+m.w*v.y); }
    float signal(float v) {
      return abs(inSpan) > 1e-12 ? clamp((v - inLow) / inSpan, 0, 1) : (v >= inLow ? 1 : 0);
    }
    float4 main(float2 p) {
      float2 f = float2(p.x*toFlood.x+toFlood.z, p.y*toFlood.y+toFlood.w);
      READ_REACH
      // Influence: a Closed Field's fill reads 100% however far the curve is.
      if (outMode == 0 && regions.eval(f).a > .5) return float4(1, 1, 0, 1);
      float4 seed = seeds.eval(f);
      float w = 0; float s = 0;
      if (seed.a > 0) {
        float2 address = floor(seed.rg*2048+.5)+.5;
        float2 nearest = address+float2(seed.b-.5,(seed.a-.75)*2)*4;
        float2 away = mul(toWorld, f-nearest);
        float4 data = attributes.eval(address);
        float2 tangent = normalize(data.xy*2-1);
        float pastEnd = data.a >= .75 ? 1 : 0;
        float along = (data.z+(data.a-.5-pastEnd*.25)*4/1024)*total;
        // A seed holds the nearest point of its own texel's centre. This pixel's lies a
        // fraction of a texel further along the curve; corners and ends stay where they are.
        // The same step also squares it to the curve rather than its flattened chord, as the
        // CPU sampler does.
        float limit = .1*length(away)+1.5*texelWorld;
        float slide = pastEnd > 0 ? 0 : clamp(dot(away,tangent),-limit,limit);
        away -= tangent*slide;
        along += slide;
        nearest += mul(fromWorld,tangent*slide);
        float d = length(away);
        w = d > radius ? 0 : (d <= inner || inner >= radius ? 1 : (radius-d)/(radius-inner));
        // Influence is the fade itself, a signal with a whole contribution where it reaches.
        // Past Radius it still reads zero, marked in blue, where curve data reads nothing at all.
        if (outMode == 0) return w > 0 ? float4(w, 1, 0, 1) : float4(0, 0, 1, 1);
        if (w > 0) {
          float scalar = 0; float2 vector = float2(0); bool vectorOut = false;
          if (outMode == 1) scalar = d;
          else if (outMode == 2) scalar = tangent.x*away.y-tangent.y*away.x < 0 ? -d : d;
          else if (outMode == 3) scalar = regions.eval(f).a > .5 ? -d : d;
          else if (outMode == 4) scalar = alongSpan > 0 ? clamp((along-alongLow)/alongSpan,0,1) : 0;
          else if (outMode == 5) scalar = max(0,along-alongLow);
          else {
            vectorOut = true;
            if (outMode == 9) vector = mul(toSpace,-away);
            else if (outMode == 10) vector = float2(dot(positionX,float3(nearest,1)),dot(positionY,float3(nearest,1)));
            else if (outMode == 8) {
              vector = mul(toSpace,-away);
              float l = length(vector);
              vector = l > 0 ? vector/l : float2(0);
            } else {
              vector = mul(toSpace,tangent);
              float l = length(vector);
              vector = l > 0 ? vector/l : tangent;
              if (outMode == 7) vector = float2(-vector.y,vector.x);
            }
          }
          if (!vectorOut) s = signal(scalar);
          else if (component == 1) s = signal(vector.x);
          else if (component == 2) s = signal(vector.y);
          else if (component == 3) s = signal(length(vector));
          else if (component == 4) s = signal(degrees(atan(vector.y,vector.x)));
          else s = signal(channel == 0 ? vector.x : channel == 1 ? vector.y : length(vector));
        }
      }
      // The signal and its contribution, for the Field program above (skia_field_pass_shader.cpp).
      return float4(s, w, outMode == 0 ? 1 : 0, 1);
    }
  )";

// Radius and Inner Radius are uniforms unless the Field's own layers drive them per pixel, so a
// Field without layers keeps the shader it always had. The flood already reaches `reach`.
sk_sp<SkRuntimeEffect> make_signal_effect(bool driven_radius, bool driven_inner) {
  const std::string_view radius_uniform = driven_radius ? "uniform shader radiusMap; uniform float reach;\n" : "uniform float radius;\n";
  const std::string_view inner_uniform = driven_inner ? "uniform shader innerMap;\n" : "uniform float inner;\n";
  const std::string_view radius_read = driven_radius ? "float radius = clamp(float(radiusMap.eval(p).r), 1e-6, reach);\n" : "";
  const std::string_view inner_read = driven_inner ? "float inner = max(float(innerMap.eval(p).r), 0);\n" : "";
  const std::string_view body = kSignalSource;
  const std::string_view marker = "READ_REACH";
  const auto at = body.find(marker);
  std::string source;
  source.reserve(radius_uniform.size() + inner_uniform.size() + body.size() + radius_read.size() + inner_read.size());
  source.append(radius_uniform).append(inner_uniform).append(body.substr(0, at));
  source.append(radius_read).append(inner_read).append(body.substr(at + marker.size()));
  return compile(source.c_str());
}
const sk_sp<SkRuntimeEffect>& signal_effect(bool driven_radius, bool driven_inner) {
  if (driven_radius && driven_inner) {
    static const auto effect = make_signal_effect(true, true);
    return effect;
  }
  if (driven_radius) {
    static const auto effect = make_signal_effect(true, false);
    return effect;
  }
  if (driven_inner) {
    static const auto effect = make_signal_effect(false, true);
    return effect;
  }
  static const auto effect = make_signal_effect(false, false);
  return effect;
}
}  // namespace

sk_sp<SkShader> path_field_signal_shader(const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program_pointer,
    int channel, core::Rect field_bounds, core::Rect bounds, double scale, sk_sp<SkShader> radius_map, sk_sp<SkShader> inner_map) {
  const auto& runtime = signal_effect(bool(radius_map), bool(inner_map));
  if (!runtime || !program_pointer || !(scale > 0)) return nullptr;
  const auto& program = *program_pointer;
  // The sharpest retained flood of this curve: prepare built it for this quality or a finer one.
  Flood* flood{};
  for (auto& entry : render_caches().get<Cache>().entries)
    if (entry.seeds && entry.field_bounds == field_bounds && same_program(entry, program_pointer) &&
        (!flood || entry.scale > flood->scale)) flood = &entry;
  const auto to_owner = core::inverse(program.owner_to_world);
  const auto empty = SkShaders::Color(SkColors::kTransparent, nullptr);
  SkRuntimeShaderBuilder builder(runtime);
  const bool ready = flood && flood->seeds && flood->attributes && to_owner;
  const SkSamplingOptions nearest{};
  builder.child("seeds") = ready ? flood->seeds->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, nearest) : empty;
  builder.child("attributes") = ready ? flood->attributes->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest) : empty;
  builder.child("regions") = ready && flood->regions
      ? flood->regions->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest) : empty;
  const double flood_scale = ready ? flood->scale : 1.0;
  const auto domain = ready ? flood->domain : core::Rect{};
  builder.uniform("toFlood") = SkV4{float(flood_scale / scale), float(flood_scale / scale),
      float((bounds.x - domain.x) * flood_scale), float((bounds.y - domain.y) * flood_scale)};
  const auto flood_to_world = core::compose(program.owner_to_world,
      core::AffineTransform{1 / flood_scale, 0, 0, 1 / flood_scale, domain.x, domain.y});
  builder.uniform("toWorld") = SkV4{float(flood_to_world.a), float(flood_to_world.b), float(flood_to_world.c), float(flood_to_world.d)};
  const auto world_to_flood = core::inverse(flood_to_world);
  builder.uniform("fromWorld") = world_to_flood
      ? SkV4{float(world_to_flood->a), float(world_to_flood->b), float(world_to_flood->c), float(world_to_flood->d)}
      : SkV4{1, 0, 0, 1};
  builder.uniform("texelWorld") = float(std::max(std::hypot(flood_to_world.a, flood_to_world.b),
                                                 std::hypot(flood_to_world.c, flood_to_world.d)));
  const bool local = program.data.space == core::ObjectFieldSpace::local && to_owner;
  builder.uniform("toSpace") = local ? SkV4{float(to_owner->a), float(to_owner->b), float(to_owner->c), float(to_owner->d)}
                                     : SkV4{1, 0, 0, 1};
  const auto flood_to_space = local ? core::compose(*to_owner, flood_to_world) : flood_to_world;
  builder.uniform("positionX") = SkV3{float(flood_to_space.a), float(flood_to_space.c), float(flood_to_space.tx)};
  builder.uniform("positionY") = SkV3{float(flood_to_space.b), float(flood_to_space.d), float(flood_to_space.ty)};
  builder.uniform("outMode") = int(program.data.output);
  builder.uniform("component") = int(program.data.component);
  if (radius_map) {
    builder.child("radiusMap") = std::move(radius_map);
    builder.uniform("reach") = float(program.radius);
  } else {
    builder.uniform("radius") = float(program.radius);
  }
  if (inner_map) builder.child("innerMap") = std::move(inner_map);
  else builder.uniform("inner") = float(program.data.inner_radius);
  builder.uniform("total") = float(program.total_length);
  builder.uniform("alongLow") = float(program.along_low);
  builder.uniform("alongSpan") = float(program.along_high - program.along_low);
  builder.uniform("inLow") = float(program.data.input_low);
  builder.uniform("inSpan") = float(program.data.input_high - program.data.input_low);
  builder.uniform("channel") = channel;
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
