#include "skia_particle_batch.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/particle_output.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace vecto::renderer::detail {
namespace {
constexpr int kGutter = 2;          // transparent texels keep sampled edges antialiased
constexpr int kMaximumStamp = 1024; // larger artwork draws exact members instead
constexpr std::size_t kMeshInstances = 16384; // 65536 uint16 vertices per mesh

struct Vertex { SkPoint position, uv; SkColor4f color; };

sk_sp<SkMeshSpecification> specification() {
  static const auto value = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {
      {A::Type::kFloat2, offsetof(Vertex, position), SkString("xy")},
      {A::Type::kFloat2, offsetof(Vertex, uv), SkString("uv")},
      {A::Type::kFloat4, offsetof(Vertex, color), SkString("rgba")}};
    const V varyings[] = {{V::Type::kFloat2, SkString("uv")}, {V::Type::kFloat4, SkString("rgba")}};
    // Same untagged identity convention as the float triangle mesh: numeric
    // working-space values pass through and OCIO alone applies the display view.
    auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings,
      SkString(R"(Varyings main(const in Attributes a) {
        Varyings v; v.position=a.xy; v.uv=a.uv; v.rgba=a.rgba; return v;
      })"), SkString(R"(uniform shader stamp;
      float2 main(const in Varyings v, out half4 color) {
        color=stamp.eval(v.uv)*half4(v.rgba); return v.position;
      })"), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification) throw std::runtime_error(result.error.c_str());
    return result.specification;
  }();
  return value;
}

sk_sp<SkMesh::IndexBuffer> quad_indices() {
  static const auto value = [] {
    std::vector<std::uint16_t> indices;
    indices.reserve(kMeshInstances * 6);
    for (std::size_t quad = 0; quad < kMeshInstances; ++quad) {
      const auto base = static_cast<std::uint16_t>(quad * 4);
      for (const int offset : {0, 1, 2, 0, 2, 3}) indices.push_back(static_cast<std::uint16_t>(base + offset));
    }
    return SkMeshes::MakeIndexBuffer(indices.data(), indices.size() * sizeof(std::uint16_t));
  }();
  return value;
}

template<class Visit> void visit_solid_colors(const core::DrawItem& item, Visit&& visit) {
  for (const auto& entry : item.appearance_program.view()) visit(entry.color);
  for (const auto& layer : item.appearance_layers.view()) visit(layer.color);
  for (const auto& style : item.style_program.view())
    for (const auto& entry : style.entries.view()) visit(entry.color);
}

// One base color across every visible template paint lets a white stamp take
// each member's exact recolor; multi-color artwork is drawn per member instead.
std::optional<core::Color> single_color(const std::vector<core::DrawItem>& artwork) {
  std::optional<core::Color> result;
  bool mixed{};
  for (const auto& item : artwork) {
    if (!item.paint_visible) continue;
    visit_solid_colors(item, [&](const core::Color& color) {
      if (!result) result = color;
      else if (*result != color) mixed = true;
    });
  }
  return mixed ? std::nullopt : result;
}

core::DrawItem whitened(core::DrawItem item) {
  const core::Color white{1.0, 1.0, 1.0, 1.0};
  for (auto& entry : item.appearance_program) entry.color = white;
  for (auto& layer : item.appearance_layers) layer.color = white;
  for (auto& style : item.style_program)
    for (auto& entry : style.entries) entry.color = white;
  item.color = white;
  return item;
}

bool opacity_only(const std::optional<core::ParticlePaint>& paint) {
  return !paint || (paint->hue == 0 && paint->saturation == 0 && paint->lightness == 0 &&
                    paint->color == core::Color{255, 255, 255, 255});
}
}  // namespace

bool ParticleStampCache::draw(SkCanvas& canvas, const core::DrawItem& item, core::AffineTransform board_inverse,
                              const ParticleMemberDraw& draw_member, SceneDrawMetrics& metrics) {
  const auto& batch = *item.particle_batch;
  if (batch.templates.empty() || std::ranges::any_of(batch.templates, [](const auto& entry) {
        return !entry.artwork || entry.artwork->empty(); })) return false;
  if (batch.instances.empty()) return true;
  const auto view = canvas.getLocalToDeviceAs3x3();
  if (view.hasPerspective()) return false;
  const double device = std::sqrt(std::abs(double(view.getScaleX()) * view.getScaleY() -
                                           double(view.getSkewX()) * view.getSkewY()));
  // Members are similarities in the board frame: rotation, uniform scale, offset.
  thread_local std::vector<core::AffineTransform> poses;
  poses.clear(); poses.reserve(batch.instances.size());
  double largest{};
  for (const auto& instance : batch.instances) {
    const auto pose = core::compose(board_inverse, instance.placement);
    const double scale = std::hypot(pose.a, pose.b);
    if (!(scale > 0) || !std::isfinite(scale) ||
        std::abs(pose.a - pose.d) > 1e-9 * scale || std::abs(pose.b + pose.c) > 1e-9 * scale) return false;
    largest = std::max(largest, scale);
    poses.push_back(pose);
  }
  const bool true_color = std::ranges::all_of(batch.instances, [](const auto& instance) {
    return opacity_only(instance.paint);
  });
  std::optional<core::Color> base;
  if (!true_color) {
    // One base color across every template lets white stamps take exact recolors.
    for (const auto& entry : batch.templates) {
      const auto color = single_color(*entry.artwork);
      if (!color || (base && *base != *color)) return false;
      base = color;
    }
  }
  // Resolution covers the largest member at the current zoom, rounded up to a
  // power of two so zoom changes reuse stamps; smaller members use mipmaps.
  const double needed = device * largest;
  if (!(needed > 0) || !std::isfinite(needed)) return true;
  const int level = static_cast<int>(std::ceil(std::log2(needed)));
  const double resolution = std::ldexp(1.0, level);
  // Templates stack vertically in one atlas so mixed prototypes stay one mesh.
  struct Cell final { double origin_x{}, origin_y{}; int width{}, height{}, top{}; };
  std::vector<Cell> cells;
  int atlas_width{}, atlas_height{};
  for (const auto& entry : batch.templates) {
    const auto& frame = entry.visual_bounds;
    Cell cell;
    const double width = std::ceil(std::max(0.0, frame.width) * resolution);
    const double height = std::ceil(std::max(0.0, frame.height) * resolution);
    if (!std::isfinite(width) || !std::isfinite(height) ||
        width > kMaximumStamp - 2 * kGutter || height > kMaximumStamp - 2 * kGutter) return false;
    cell.width = static_cast<int>(width) + 2 * kGutter;
    cell.height = static_cast<int>(height) + 2 * kGutter;
    cell.origin_x = frame.x - kGutter / resolution; cell.origin_y = frame.y - kGutter / resolution;
    cell.top = atlas_height;
    atlas_width = std::max(atlas_width, cell.width); atlas_height += cell.height;
    cells.push_back(cell);
  }
  if (atlas_height > 4 * kMaximumStamp) return false;

  Key key{{}, true_color, level};
  for (const auto& entry : batch.templates) std::get<0>(key).push_back(entry.artwork.get());
  auto found = entries_.find(key);
  if (found != entries_.end() && (found->second.artwork.size() != batch.templates.size() ||
      !std::ranges::equal(found->second.artwork, batch.templates, [](const auto& cached, const auto& entry) {
        return cached.lock() == entry.artwork; }))) {
    bytes_ -= found->second.bytes; entries_.erase(found); found = entries_.end();
  }
  if (found == entries_.end()) {
    auto surface = canvas.makeSurface(working_info(atlas_width, atlas_height));
    if (!surface) return false;
    auto* stamp = surface->getCanvas();
    stamp->clear(SK_ColorTRANSPARENT);
    for (std::size_t index = 0; index < batch.templates.size(); ++index) {
      const auto& cell = cells[index];
      stamp->save();
      stamp->clipRect(SkRect::MakeXYWH(0, float(cell.top), float(cell.width), float(cell.height)));
      stamp->translate(0, static_cast<float>(cell.top));
      stamp->scale(static_cast<float>(resolution), static_cast<float>(resolution));
      stamp->translate(static_cast<float>(-cell.origin_x), static_cast<float>(-cell.origin_y));
      for (const auto& member : *batch.templates[index].artwork) {
        if (!member.paint_visible) continue;
        if (true_color) draw_member(*stamp, member);
        else draw_member(*stamp, whitened(member));
      }
      stamp->restore();
    }
    auto image = surface->makeImageSnapshot();
    if (!image) return false;
    if (auto* recording = canvas.recordingContext()) {
      if (auto* direct = recording->asDirectContext())
        if (auto mipmapped = SkImages::TextureFromImage(direct, image, skgpu::Mipmapped::kYes)) image = std::move(mipmapped);
    } else if (auto mipmapped = image->withDefaultMipmaps()) image = std::move(mipmapped);
    const auto size = static_cast<std::size_t>(atlas_width) * static_cast<std::size_t>(atlas_height) * 8U * 4U / 3U;
    while (bytes_ + size > budget_ && !entries_.empty()) {
      auto victim = std::ranges::min_element(entries_, {}, [](const auto& entry) { return entry.second.used; });
      bytes_ -= victim->second.bytes; entries_.erase(victim);
    }
    Entry entry{{}, std::move(image), size, 0};
    for (const auto& source : batch.templates) entry.artwork.push_back(source.artwork);
    found = entries_.emplace(key, std::move(entry)).first;
    bytes_ += size;
    ++metrics.effect_surface_allocations;
  }
  found->second.used = ++sequence_;
  // Mipmaps cross cell edges only beyond the transparent gutter at fine levels.
  const auto shader = found->second.image->makeShader(
      SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
  if (!shader) return false;

  const float stale = item.stale ? 0.55F : 1.0F;
  thread_local std::vector<Vertex> vertices;
  SkRect bounds = SkRect::MakeEmpty();
  const auto flush = [&] {
    if (vertices.empty()) return;
    const auto count = vertices.size();
    auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), count * sizeof(Vertex));
    SkMesh::ChildPtr children[] = {shader};
    auto result = SkMesh::MakeIndexed(specification(), SkMesh::Mode::kTriangles, buffer, count, 0,
        quad_indices(), count / 4 * 6, 0, nullptr, children, bounds);
    vertices.clear(); bounds = SkRect::MakeEmpty();
    if (!result.mesh.isValid()) return;
    SkPaint paint;
    canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
    ++metrics.draw_calls;
  };
  vertices.clear(); vertices.reserve(std::min(batch.instances.size(), kMeshInstances) * 4);
  for (std::size_t index = 0; index < batch.instances.size(); ++index) {
    const auto& instance = batch.instances[index];
    const auto& cell = cells[instance.template_index];
    const auto& pose = poses[index];
    const double w = cell.width / resolution, h = cell.height / resolution;
    const std::array<core::Point, 4> corners{{{cell.origin_x, cell.origin_y}, {cell.origin_x + w, cell.origin_y},
        {cell.origin_x + w, cell.origin_y + h}, {cell.origin_x, cell.origin_y + h}}};
    const float top = static_cast<float>(cell.top), bottom = static_cast<float>(cell.top + cell.height);
    const std::array<SkPoint, 4> uv{{{0, top}, {float(cell.width), top}, {float(cell.width), bottom}, {0, bottom}}};
    std::array<SkPoint, 4> quad;
    for (std::size_t corner = 0; corner < 4; ++corner) {
      const auto point = core::transform_point(pose, corners[corner]);
      quad[corner] = {static_cast<float>(point.x), static_cast<float>(point.y)};
    }
    SkRect extent; extent.setBounds(quad);
    if (canvas.quickReject(extent)) continue; // offscreen members still simulate
    bounds.join(extent);
    const double opacity = instance.paint ? instance.paint->opacity : 1.0;
    SkColor4f color;
    if (true_color) {
      const auto alpha = static_cast<float>(opacity) * stale;
      color = {alpha, alpha, alpha, alpha};
    } else {
      const auto tinted = instance.paint ? core::particle_paint_color(*instance.paint, *base) : *base;
      color = working_color(tinted);
      color.fA *= static_cast<float>(opacity) * stale;
      color.fR *= color.fA; color.fG *= color.fA; color.fB *= color.fA;
    }
    for (std::size_t corner = 0; corner < 4; ++corner) vertices.push_back({quad[corner], uv[corner], color});
    if (vertices.size() == kMeshInstances * 4) flush();
  }
  flush();
  metrics.items_visited += batch.instances.size();
  return true;
}
}  // namespace vecto::renderer::detail
