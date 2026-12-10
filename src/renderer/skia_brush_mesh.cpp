#include "skia_brush_mesh.hpp"
#include "skia_brush_texture.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkMeshGanesh.h"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <numeric>
#include <span>
#include <unordered_map>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {
struct Vertex final { SkPoint position, uv; SkColor4f color; };
sk_sp<SkMeshSpecification> specification() {
  static const auto result = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {
        {A::Type::kFloat2, offsetof(Vertex, position), SkString("xy")},
        {A::Type::kFloat2, offsetof(Vertex, uv), SkString("uv")},
        {A::Type::kFloat4, offsetof(Vertex, color), SkString("rgba")}};
    const V varyings[] = {{V::Type::kFloat2, SkString("uv")},
                         {V::Type::kFloat4, SkString("rgba")}};
    // Match the shared float mesh: untagged linear working values, OCIO view.
    return SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings,
        SkString(R"(Varyings main(const in Attributes a) {
          Varyings v; v.position=a.xy; v.uv=a.uv; v.rgba=a.rgba; return v;
        })"), SkString(R"(float2 main(const in Varyings v, out half4 color) {
          color=half4(v.rgba); return v.uv;
        })"), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
  }();
  return result.specification;
}

struct Tip final {
  int size{}, sides{};
  sk_sp<SkShader> shader;
  std::uint64_t sequence{};
  std::size_t bytes() const { return static_cast<std::size_t>(size) * size * 8U * 4U / 3U; }
};
struct TipCache final { std::vector<Tip> tips; std::uint64_t sequence{}; };
TipCache& tip_cache() { return render_caches().get<TipCache>(); }

sk_sp<SkShader> tip_shader(SkCanvas& target, int size, int sides) {
  auto& cache = tip_cache();
  for (auto& tip : cache.tips) if (tip.size == size && tip.sides == sides) {
    tip.sequence = ++cache.sequence;
    return tip.shader;
  }
  auto surface = target.makeSurface(working_info(size, size));
  if (!surface) return {};
  auto* canvas = surface->getCanvas();
  canvas->clear(SK_ColorTRANSPARENT);
  SkPathBuilder path;
  const float center = size * 0.5F, radius = center - 2.0F;
  for (int i = 0; i < sides; ++i) {
    const double angle = i * 2.0 * std::numbers::pi / sides;
    const auto point = SkPoint::Make(center + radius * std::cos(angle),
                                    center + radius * std::sin(angle));
    if (i == 0) path.moveTo(point); else path.lineTo(point);
  }
  path.close();
  SkPaint paint;
  paint.setColor(SK_ColorWHITE);
  paint.setAntiAlias(artwork_antialias());
  canvas->drawPath(path.detach(), paint);
  auto image = surface->makeImageSnapshot();
  if (!image) return {};
  auto shader = image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
  if (!shader) return {};
  cache.tips.push_back({size, sides, shader, ++cache.sequence});
  // Same-backend F16 coverage masks; no interactive readbacks or unbounded atlas.
  constexpr std::size_t budget = 12U * 1024U * 1024U;
  for (;;) {
    std::size_t bytes{};
    for (const auto& tip : cache.tips) bytes += tip.bytes();
    if (bytes <= budget) break;
    cache.tips.erase(std::ranges::min_element(cache.tips, {}, &Tip::sequence));
  }
  return shader;
}

struct Axes final { core::Point center, x, y; };
Axes mark_axes(const geometry::BrushMark& mark) {
  const auto& points = mark.contours.front();
  const auto& p = points.front();
  const auto& opposite = points[points.size() / 2];
  const core::Point center{(p.x + opposite.x) * 0.5, (p.y + opposite.y) * 0.5};
  const auto& quarter = points[points.size() / 4];
  return {center, {p.x - center.x, p.y - center.y},
                  {quarter.x - center.x, quarter.y - center.y}};
}
}  // namespace

void clear_brush_mesh_cache() { tip_cache() = {}; }

sk_sp<SkShader> brush_image_tip_shader(const core::BrushTextureImage& image) {
  const auto pixels = brush_image(image);
  if (!pixels) return {};
  auto shader = pixels->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
  // Gray coverage g becomes unpremultiplied white (1, 1, 1, g): premultiplied (g, g, g, g).
  constexpr float matrix[20] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0};
  return shader ? shader->makeWithColorFilter(SkColorFilters::Matrix(matrix)) : nullptr;
}

namespace {
// Image-tip vertices of `marks` (indices into the coverage), uploaded to the GPU.
bool build_image_mesh(GrDirectContext* direct, const geometry::BrushCoverage& coverage,
                      std::span<const SkColor4f> colors, std::span<const std::uint32_t> marks, bool contact,
                      BrushMesh& mesh, SceneDrawMetrics& metrics) {
  const double width = coverage.tip_image.width, height = coverage.tip_image.height;
  std::vector<Vertex> vertices;
  vertices.reserve(marks.size() * 6U);
  for (const auto i : marks) {
    const auto& mark = coverage.marks[i];
    const auto to_uv = mark.tip_frame ? core::inverse(*mark.tip_frame) : std::nullopt;
    if (!to_uv || colors[i].fA <= 0) continue;
    auto color = colors[i];
    color.fR *= color.fA; color.fG *= color.fA; color.fB *= color.fA;
    const auto vertex = [&](core::Point p) {
      const auto uv = core::transform_point(*to_uv, p);
      const auto origin = contact ? geometry::brush_tip_texture_origin(*coverage.tip_texture, mark.tip_texture_index) : core::Point{};
      const auto texel = contact ? core::Point{uv.x + origin.x, uv.y + origin.y} : core::Point{uv.x * width, uv.y * height};
      return Vertex{SkPoint::Make(float(p.x), float(p.y)), SkPoint::Make(float(texel.x), float(texel.y)), color};
    };
    // Stamp quads and their Dual Brush cell pieces are convex: fan triangles.
    for (const auto& contour : mark.contours)
      for (std::size_t k = 1; k + 1 < contour.size(); ++k)
        for (const auto& p : {contour[0], contour[k], contour[k + 1]}) vertices.push_back(vertex(p));
  }
  if (vertices.empty()) { mesh = {}; mesh.tip_size = -1; return true; }
  SkRect bounds = SkRect::MakeLTRB(vertices.front().position.x(), vertices.front().position.y(),
                                   vertices.front().position.x(), vertices.front().position.y());
  for (const auto& v : vertices) {
    bounds.fLeft = std::min(bounds.fLeft, v.position.x()); bounds.fTop = std::min(bounds.fTop, v.position.y());
    bounds.fRight = std::max(bounds.fRight, v.position.x()); bounds.fBottom = std::max(bounds.fBottom, v.position.y());
  }
  auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
  auto gpu = buffer ? SkMeshes::CopyVertexBuffer(direct, buffer) : nullptr;
  if (!gpu) return false;
  mesh = {std::move(gpu), bounds, vertices.size(), vertices.size() * sizeof(Vertex), -1};
  ++metrics.brush_mesh_uploads;
  return true;
}

bool draw_image_mesh(SkCanvas& canvas, const BrushMesh& mesh, const sk_sp<SkShader>& shader,
                     const sk_sp<SkBlender>& blender, SceneDrawMetrics& metrics) {
  if (!mesh.vertices) return true;  // every mark of the group is transparent
  const auto result = SkMesh::Make(specification(), SkMesh::Mode::kTriangles, mesh.vertices,
      mesh.vertex_count, 0, nullptr, {}, mesh.bounds);
  if (!result.mesh.isValid()) return false;
  SkPaint paint;
  paint.setShader(shader);
  if (blender) paint.setBlender(blender);
  canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kModulate), paint);
  ++metrics.brush_mesh_batches;
  ++metrics.draw_calls;
  return true;
}

core::Rect mark_bounds(const geometry::BrushMark& mark) {
  double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (const auto& contour : mark.contours)
    for (const auto& p : contour) {
      left = std::min(left, p.x); top = std::min(top, p.y);
      right = std::max(right, p.x); bottom = std::max(bottom, p.y);
    }
  return left <= right ? core::Rect{left, top, right - left, bottom - top} : core::Rect{};
}

// Greedy coloring of the marks' bounds overlap graph: every mark joins the first group
// holding no mark it overlaps. A uniform grid of the largest mark size finds the
// candidates, so each mark checks only its neighbors.
std::vector<std::vector<std::uint32_t>> overlap_free_groups(const geometry::BrushCoverage& coverage) {
  std::vector<core::Rect> bounds;
  bounds.reserve(coverage.marks.size());
  double cell = 0.0;
  for (const auto& mark : coverage.marks) {
    bounds.push_back(mark_bounds(mark));
    cell = std::max({cell, bounds.back().width, bounds.back().height});
  }
  std::vector<std::vector<std::uint32_t>> groups;
  if (bounds.empty() || !(cell > 0.0) || !std::isfinite(cell)) return groups;
  std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
  const auto key = [](std::int64_t x, std::int64_t y) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32U) | static_cast<std::uint32_t>(y);
  };
  std::vector<std::uint32_t> group_of(bounds.size());
  std::vector<char> taken;
  for (std::uint32_t i = 0; i < bounds.size(); ++i) {
    const auto& b = bounds[i];
    const auto cx = static_cast<std::int64_t>(std::floor(b.x / cell)), cy = static_cast<std::int64_t>(std::floor(b.y / cell));
    taken.assign(groups.size(), 0);
    for (std::int64_t y = cy - 1; y <= cy + 1; ++y)
      for (std::int64_t x = cx - 1; x <= cx + 1; ++x)
        if (const auto found = grid.find(key(x, y)); found != grid.end())
          for (const auto other : found->second) {
            const auto& o = bounds[other];
            if (b.x <= o.x + o.width && o.x <= b.x + b.width && b.y <= o.y + o.height && o.y <= b.y + b.height)
              taken[group_of[other]] = 1;
          }
    const auto free = std::ranges::find(taken, 0);
    group_of[i] = static_cast<std::uint32_t>(free - taken.begin());
    if (group_of[i] == groups.size()) groups.emplace_back();
    groups[group_of[i]].push_back(i);
    grid[key(cx, cy)].push_back(i);
  }
  return groups;
}
}  // namespace

bool draw_brush_image_mesh(SkCanvas& canvas, const geometry::BrushCoverage& coverage,
                           std::span<const SkColor4f> colors, BrushMesh& mesh,
                           SceneDrawMetrics& metrics, const sk_sp<SkShader>& contact) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || coverage.marks.empty() || colors.size() != coverage.marks.size() ||
      canvas.getTotalMatrix().hasPerspective() || coverage.tip_image.pixels.empty()) return false;
  const auto shader = contact ? contact : brush_image_tip_shader(coverage.tip_image);
  if (!shader || !specification()) return false;
  // Image uv is resolution independent, so the mesh survives zoom; -1 marks it.
  if (!mesh.vertices || mesh.tip_size != -1) {
    std::vector<std::uint32_t> all(coverage.marks.size());
    std::iota(all.begin(), all.end(), 0U);
    if (!build_image_mesh(direct, coverage, colors, all, bool(contact), mesh, metrics) || !mesh.vertices) return false;
  }
  return draw_image_mesh(canvas, mesh, shader, nullptr, metrics);
}

bool draw_brush_image_mesh_groups(SkCanvas& canvas, const geometry::BrushCoverage& coverage,
                                  std::span<const SkColor4f> colors, std::vector<BrushMesh>& meshes,
                                  SceneDrawMetrics& metrics, const sk_sp<SkShader>& contact,
                                  const sk_sp<SkBlender>& blender) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || coverage.marks.empty() || colors.size() != coverage.marks.size() ||
      canvas.getTotalMatrix().hasPerspective() || coverage.tip_image.pixels.empty()) return false;
  const auto shader = contact ? contact : brush_image_tip_shader(coverage.tip_image);
  if (!shader || !specification()) return false;
  if (meshes.empty()) {
    const auto groups = overlap_free_groups(coverage);
    meshes.resize(groups.size());
    for (std::size_t g = 0; g < groups.size(); ++g)
      if (!build_image_mesh(direct, coverage, colors, groups[g], bool(contact), meshes[g], metrics)) {
        meshes.clear();
        return false;
      }
  }
  for (const auto& mesh : meshes)
    if (!draw_image_mesh(canvas, mesh, shader, blender, metrics)) return false;
  return true;
}

sk_sp<SkShader> brush_contact_shader(const geometry::BrushCoverage& coverage) {
  if (!coverage.tip_texture) return {};
  const auto grain = brush_texture_shader(*coverage.tip_texture);
  if (!grain || coverage.tip_image.pixels.empty()) return grain;
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader tip; uniform shader grain;
    uniform float2 imageSize;
    half4 main(float2 p) {
      float2 uv = p - 4.0 * floor(p / 4.0) - 1.5;
      return tip.eval(uv * imageSize) * grain.eval(p);
    }
  )")).effect;
  const auto tip = brush_image_tip_shader(coverage.tip_image);
  if (!effect || !tip) return {};
  SkRuntimeShaderBuilder builder(effect);
  builder.child("tip") = tip; builder.child("grain") = grain;
  builder.uniform("imageSize") = SkV2{float(coverage.tip_image.width), float(coverage.tip_image.height)};
  return builder.makeShader();
}

bool draw_brush_mesh(SkCanvas& canvas, const geometry::BrushCoverage& coverage,
                     std::span<const SkColor4f> colors, BrushMesh& mesh,
                     SceneDrawMetrics& metrics) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || coverage.marks.empty() || colors.size() != coverage.marks.size() ||
      canvas.getTotalMatrix().hasPerspective()) return false;
  const auto& matrix = canvas.getTotalMatrix();
  const auto sides = coverage.marks.front().contours.empty() ? 0U :
      coverage.marks.front().contours.front().size();
  if (sides != 16 && sides != 32) return false;
  double maximum_radius{};
  for (const auto& mark : coverage.marks) {
    if (mark.contours.size() != 1 || mark.contours.front().size() != sides) return false;
    const auto axes = mark_axes(mark);
    const auto device_length = [&](core::Point p) {
      return std::hypot(matrix.getScaleX() * p.x + matrix.getSkewX() * p.y,
                        matrix.getSkewY() * p.x + matrix.getScaleY() * p.y);
    };
    maximum_radius = std::max(maximum_radius, device_length(axes.x) + device_length(axes.y));
  }
  // At least two mask samples per device pixel, with a transparent filter gutter.
  // Very large tips use exact paths rather than magnifying a low-resolution mask.
  const double required = std::ceil(maximum_radius * 4.0 + 4.0);
  if (!std::isfinite(required) || required > 1024.0) return false;
  const int size = static_cast<int>(std::bit_ceil(static_cast<unsigned>(std::max(32.0, required))));
  const auto shader = tip_shader(canvas, size, static_cast<int>(sides));
  const auto spec = specification();
  if (!shader || !spec) return false;
  if (!mesh.vertices || mesh.tip_size != size) {
    std::vector<Vertex> vertices;
    vertices.reserve(coverage.marks.size() * 6U);
    const float extent = static_cast<float>(size) / (size - 4);
    constexpr std::array<SkPoint, 6> corners{{{-1, -1}, {1, -1}, {1, 1},
                                             {-1, -1}, {1, 1}, {-1, 1}}};
    SkRect bounds = SkRect::MakeEmpty();
    for (std::size_t i = 0; i < coverage.marks.size(); ++i) {
      const auto axes = mark_axes(coverage.marks[i]);
      auto color = colors[i];
      color.fR *= color.fA; color.fG *= color.fA; color.fB *= color.fA;
      for (const auto corner : corners) {
        const auto position = SkPoint::Make(
            axes.center.x + extent * (corner.x() * axes.x.x + corner.y() * axes.y.x),
            axes.center.y + extent * (corner.x() * axes.x.y + corner.y() * axes.y.y));
        vertices.push_back({position, {(corner.x() + 1) * size * 0.5F,
                                      (corner.y() + 1) * size * 0.5F}, color});
      }
    }
    if (vertices.empty()) return false;
    bounds.setLTRB(vertices.front().position.x(), vertices.front().position.y(),
                   vertices.front().position.x(), vertices.front().position.y());
    for (const auto& vertex : vertices) {
      bounds.fLeft = std::min(bounds.fLeft, vertex.position.x());
      bounds.fTop = std::min(bounds.fTop, vertex.position.y());
      bounds.fRight = std::max(bounds.fRight, vertex.position.x());
      bounds.fBottom = std::max(bounds.fBottom, vertex.position.y());
    }
    auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
    if (!buffer) return false;
    auto gpu = SkMeshes::CopyVertexBuffer(direct, buffer);
    if (!gpu) return false;
    mesh = {std::move(gpu), bounds, vertices.size(), vertices.size() * sizeof(Vertex), size};
    ++metrics.brush_mesh_uploads;
  }
  const auto result = SkMesh::Make(spec, SkMesh::Mode::kTriangles, mesh.vertices,
      mesh.vertex_count, 0, nullptr, {}, mesh.bounds);
  if (!result.mesh.isValid()) return false;
  SkPaint paint;
  paint.setShader(shader);
  // Vertex tint and alpha-mask shader multiply; SrcOver between primitives keeps
  // the original mark order and accumulation of partially transparent dabs.
  canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kModulate), paint);
  ++metrics.brush_mesh_batches;
  ++metrics.draw_calls;
  return true;
}
}  // namespace vecto::renderer::detail
