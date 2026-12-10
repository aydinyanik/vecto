// The camera solve's point cloud overlay (TRACK-003 T3a-2; spec 11.3).
#include "vecto/platform/environment.hpp"
#include "skia_solve_cloud_overlay.hpp"
#include "canvas_background_palette.hpp"
#include "skia_working_color.hpp"
#include "skia_lens_optics.hpp"
#include "skia_solve_mesh.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkMeshGanesh.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::renderer {
namespace {
constexpr std::size_t kMeshPoints = detail::kSolveMeshQuads;
struct Vertex { float x, y, z, error, u, v; };
constexpr std::array<std::array<float, 2>, 4> kCorners{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
// The rings as shares of the outer radius R (point_cloud_radius): a landmark's halo spans
// [kHaloIn, 1] R and its band colour [kRingIn, kRingOut] R (open inside kHaloIn, where the marker of
// a feature tracked on this frame sits); a selected landmark's ring in the marker colour spans
// [kSelectIn, kSelectOut] R over a halo [kSelectHaloIn, kSelectHaloOut] R, on quads reaching kSelectQuad.
constexpr float kHaloIn = .4f, kRingIn = .55f, kRingOut = .9f;
constexpr float kSelectHaloIn = 1.3f, kSelectIn = 1.4f, kSelectOut = 1.62f, kSelectHaloOut = 1.75f, kSelectQuad = 1.8f;
constexpr float kSelectedFlag = -1; // the error attribute of a selection ring's vertices
std::string number(float v) { return std::to_string(v); }
// The mesh program: the solved camera, the solve's lens and the source -> device homography per
// vertex; the error band's colour per landmark; a ring over a contrast halo per fragment.
sk_sp<SkMeshSpecification> specification(const sk_sp<SkColorSpace>& space) {
  struct Cached final { sk_sp<SkColorSpace> space; sk_sp<SkMeshSpecification> spec; };
  thread_local std::vector<Cached> cache;
  for (const auto& entry : cache) if (SkColorSpace::Equals(entry.space.get(), space.get())) return entry.spec;
  using A = SkMeshSpecification::Attribute;
  using V = SkMeshSpecification::Varying;
  const A attributes[] = {
    {A::Type::kFloat3, offsetof(Vertex, x), SkString("xyz")},
    {A::Type::kFloat, offsetof(Vertex, error), SkString("error")},
    {A::Type::kFloat2, offsetof(Vertex, u), SkString("corner")}};
  const V varyings[] = {{V::Type::kFloat2, SkString("corner")}, {V::Type::kHalf4, SkString("tint")}, {V::Type::kFloat, SkString("selected")}};
  // The solve's lens through the shared GPU equation (skia_lens_optics.cpp; camera_lens_optics values):
  // lens = (focal, cx, cy, limit on |x|^2), optics = (output scale, fov tan, fisheye norm, model).
  const std::string vertex = R"(
    uniform float3x3 rotation; uniform float3 centre; uniform float4 lens; uniform float3 optics_k; uniform float2 optics_p;
    uniform float4 optics; uniform float optics_projection; uniform float3x3 homography;
    uniform float radius; uniform float warning; uniform float high; uniform float4 good; uniform float4 warn; uniform float4 bad; uniform float4 select;
  )" + std::string(detail::lens_optics_sksl()) + R"(
    Varyings main(const in Attributes a) {
      Varyings v;
      float3 c = rotation * (a.xyz - centre);
      float2 x = c.xy / max(c.z, 1e-9);
      float u = dot(x, x);
      LensOptics s; s.k = optics_k; s.p = optics_p; s.influence = 1; s.outputScale = optics.x; s.fovTan = optics.y;
      s.fishNorm = optics.z; s.model = int(optics.w); s.projection = int(optics_projection);
      float2 raw = lens.yz + lens.x * lensOptical(x, s).q;
      float3 h = homography * float3(raw, 1);
      bool hidden = c.z <= 1e-9 || u >= lens.w || h.z <= 1e-12;
      v.corner = a.corner;
      v.position = hidden ? float2(-1e7, -1e7) : h.xy / h.z + a.corner * radius;
      v.selected = a.error < -0.5 ? 1 : 0;
      v.tint = half4(a.error < -0.5 ? select : a.error > high ? bad : a.error > warning ? warn : good);
      return v;
    })";
  const auto band = [](const char* inner, const char* outer) {
    return std::string("half(clamp(") + outer + " * radius - d + 0.5, 0, 1) * clamp(d - " + inner + " * radius + 0.5, 0, 1))";
  };
  const std::string fragment = R"(
    uniform float radius; uniform float4 backing;
    float2 main(const in Varyings v, out half4 color) {
      float d = length(v.corner) * radius;
      half halo; half ring;
      if (v.selected > 0.5) {
        halo = )" + band(number(kSelectHaloIn).c_str(), number(kSelectHaloOut).c_str()) + R"(;
        ring = )" + band(number(kSelectIn).c_str(), number(kSelectOut).c_str()) + R"(;
      } else {
        halo = )" + band(number(kHaloIn).c_str(), "1.0") + R"(;
        ring = )" + band(number(kRingIn).c_str(), number(kRingOut).c_str()) + R"(;
      }
      color = mix(half4(backing), v.tint, ring) * halo;
      return v.position;
    })";
  auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings, SkString(vertex.c_str()), SkString(fragment.c_str()), space,
                                          kPremul_SkAlphaType);
  if (!result.specification) throw std::runtime_error(std::string("Point cloud mesh: ") + result.error.c_str());
  cache.push_back({space, result.specification});
  return result.specification;
}
void put(std::byte* data, const SkMeshSpecification& spec, const char* name, const float* values, std::size_t count) {
  detail::put_uniform(data, spec, name, values, count);
}
std::array<float, 4> premul(core::Color color) { return detail::premul_color(color); }
std::optional<SkPoint> apply(const std::array<double, 9>& h, core::Point p) {
  const double w = h[6] * p.x + h[7] * p.y + h[8];
  if (!(w > 1e-12)) return std::nullopt;
  return SkPoint::Make(float((h[0] * p.x + h[1] * p.y + h[2]) / w), float((h[3] * p.x + h[4] * p.y + h[5]) / w));
}
// Four vertices per point at `scale` times the unit quad, with `error` as the attribute.
void quads(std::vector<Vertex>& out, const std::array<float, 4>& p, float error, float scale) {
  for (const auto& corner : kCorners) out.push_back({p[0], p[1], p[2], error, scale * corner[0], scale * corner[1]});
}
} // namespace

struct PointCloudBuffer::Vertices final { sk_sp<SkMesh::VertexBuffer> cpu; };

PointCloudBuffer::PointCloudBuffer(std::shared_ptr<const core::SolvePointCloud> cloud)
    : cloud_(std::move(cloud)), vertices_(std::make_unique<Vertices>()) {
  if (!cloud_) throw std::invalid_argument("PointCloudBuffer needs a cloud");
  std::vector<Vertex> vertices;
  vertices.reserve(cloud_->size() * 4);
  for (const auto& p : cloud_->points) quads(vertices, p, p[3], 1);
  if (!vertices.empty()) vertices_->cpu = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
}
namespace {
// GPU resources live on the drawing thread (created, used and released on the thread that owns the
// context). The quad index buffer: one per context. The clouds drawn last: one upload per cloud and
// context, a few clouds kept. The selection rings: rebuilt when the selection changes.
sk_sp<SkMesh::IndexBuffer> gpu_indices(GrDirectContext* direct) { return detail::solve_quad_indices(direct); }
bool same_cloud(const std::weak_ptr<const core::SolvePointCloud>& a, const std::shared_ptr<const core::SolvePointCloud>& b) {
  return !a.owner_before(b) && !b.owner_before(a);
}
sk_sp<SkMesh::VertexBuffer> gpu_cloud(GrDirectContext* direct, const PointCloudBuffer& buffer) {
  struct Entry final {
    std::weak_ptr<const core::SolvePointCloud> cloud;
    GrDirectContext::DirectContextID context;
    sk_sp<SkMesh::VertexBuffer> vertices;
  };
  thread_local std::vector<Entry> cache;
  std::erase_if(cache, [](const Entry& entry) { return entry.cloud.expired(); });
  for (const auto& entry : cache)
    if (entry.context == direct->directContextID() && same_cloud(entry.cloud, buffer.shared())) return entry.vertices;
  auto vertices = SkMeshes::CopyVertexBuffer(direct, buffer.vertices().cpu);
  if (!vertices) return nullptr;
  if (cache.size() >= 4) cache.erase(cache.begin());
  cache.push_back({buffer.shared(), direct->directContextID(), vertices});
  return vertices;
}
sk_sp<SkMesh::VertexBuffer> gpu_selection(GrDirectContext* direct, const PointCloudBuffer& buffer, const std::vector<std::uint32_t>& selected) {
  struct Entry final {
    std::weak_ptr<const core::SolvePointCloud> cloud;
    GrDirectContext::DirectContextID context;
    std::vector<std::uint32_t> selected;
    sk_sp<SkMesh::VertexBuffer> vertices;
  };
  thread_local std::vector<Entry> cache;
  std::erase_if(cache, [](const Entry& entry) { return entry.cloud.expired(); });
  for (const auto& entry : cache)
    if (entry.context == direct->directContextID() && same_cloud(entry.cloud, buffer.shared()) && entry.selected == selected) return entry.vertices;
  const auto& cloud = buffer.cloud();
  std::vector<Vertex> vertices;
  vertices.reserve(selected.size() * 4);
  for (const auto i : selected) if (i < cloud.size()) quads(vertices, cloud.points[i], kSelectedFlag, kSelectQuad);
  if (vertices.empty()) return nullptr;
  auto gpu = SkMeshes::CopyVertexBuffer(direct, SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex)));
  if (!gpu) return nullptr;
  std::erase_if(cache, [&](const Entry& entry) { return entry.context == direct->directContextID() && same_cloud(entry.cloud, buffer.shared()); });
  if (cache.size() >= 4) cache.erase(cache.begin());
  cache.push_back({buffer.shared(), direct->directContextID(), selected, gpu});
  return gpu;
}
} // namespace
PointCloudBuffer::~PointCloudBuffer() = default;

std::optional<core::Point> solve_view_source(const PointCloudView& view, const std::array<double, 3>& p) noexcept {
  const auto& r = view.rotation;
  const double dx = p[0] - view.center[0], dy = p[1] - view.center[1], dz = p[2] - view.center[2];
  const double cx = r[0] * dx + r[1] * dy + r[2] * dz, cy = r[3] * dx + r[4] * dy + r[5] * dz, cz = r[6] * dx + r[7] * dy + r[8] * dz;
  if (!(cz > 1e-9)) return std::nullopt;
  const double x = cx / cz, y = cy / cz, u = x * x + y * y;
  if (!(u < double(view.limit))) return std::nullopt;
  const auto d = core::lens_distort(core::LensModelKind(view.model), {view.k1, view.k2, view.k3, view.p1, view.p2}, x, y);
  return core::Point{view.cx + view.focal * d[0], view.cy + view.focal * d[1]};
}
std::optional<core::Point> solve_view_device(const PointCloudView& view, core::Point source) noexcept {
  const auto device = apply(view.homography, source);
  if (!device) return std::nullopt;
  return core::Point{device->x(), device->y()};
}
std::optional<core::Point> point_cloud_source(const core::SolvePointCloud& cloud, std::size_t i, const PointCloudView& view) noexcept {
  if (i >= cloud.size()) return std::nullopt;
  const auto& p = cloud.points[i];
  return solve_view_source(view, {double(p[0]), double(p[1]), double(p[2])});
}
std::optional<core::Point> point_cloud_device(const core::SolvePointCloud& cloud, std::size_t i, const PointCloudView& view) noexcept {
  const auto source = point_cloud_source(cloud, i, view);
  const auto device = source ? apply(view.homography, *source) : std::nullopt;
  if (!device) return std::nullopt;
  return core::Point{device->x(), device->y()};
}

void draw_point_cloud(SkCanvas& canvas, const PointCloudBuffer& buffer, const PointCloudView& view, const CanvasBackgroundPalette& palette,
                      double device_scale) {
  const auto& cloud = buffer.cloud();
  const auto count = std::min(view.count, cloud.size());
  if (!count && view.selected.empty()) return;
  // VECTO_TRACKING_PROFILE: CPU time recording the cloud draw (the GPU work is asynchronous).
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  const auto began = std::chrono::steady_clock::now();
  const float radius = float(point_cloud_radius(device_scale));
  // The cloud lives on the footage: nothing of it is drawn (or picked) outside the plate.
  canvas.save();
  if (view.plate) {
    SkPathBuilder plate;
    plate.moveTo(float((*view.plate)[0].x), float((*view.plate)[0].y));
    for (std::size_t i = 1; i < 4; ++i) plate.lineTo(float((*view.plate)[i].x), float((*view.plate)[i].y));
    plate.close();
    canvas.clipPath(plate.detach(), true);
  }
  auto* direct = canvas.recordingContext() ? canvas.recordingContext()->asDirectContext() : nullptr;
  // GPU: the landmarks' chunks, then the selection rings. A chunk the GPU path could not draw (and
  // every later one) falls back to the raster path below; nothing is drawn twice.
  std::size_t undrawn = 0;
  bool rings_drawn = view.selected.empty();
  const auto indices = direct ? gpu_indices(direct) : nullptr;
  const auto vertices = indices && buffer.vertices().cpu ? gpu_cloud(direct, buffer) : nullptr;
  if (indices && (vertices || !count)) {
    // Colours are sRGB values (as SkPaint colours are), converted to the canvas like the other overlay draws.
    const auto spec = specification(SkColorSpace::MakeSRGB());
    auto uniforms = SkData::MakeZeroInitialized(spec->uniformSize());
    auto* data = static_cast<std::byte*>(uniforms->writable_data());
    const std::array<float, 4> good = premul(palette.solve_good), warn = premul(palette.solve_warning), bad = premul(palette.solve_high),
                               select = premul(palette.tracking_point), backing = premul(palette.tracking_backing);
    detail::put_solve_camera(data, *spec, view); put(data, *spec, "radius", &radius, 1);
    put(data, *spec, "warning", &view.warning, 1); put(data, *spec, "high", &view.high, 1);
    put(data, *spec, "good", good.data(), 4); put(data, *spec, "warn", warn.data(), 4); put(data, *spec, "bad", bad.data(), 4);
    put(data, *spec, "select", select.data(), 4); put(data, *spec, "backing", backing.data(), 4);
    const auto bounds = SkRect::Make(canvas.getDeviceClipBounds());
    // The blender combines the paint's colour (src) with the mesh program's (dst): the program's.
    const auto draw = [&](const sk_sp<SkMesh::VertexBuffer>& source, std::size_t first, std::size_t points) {
      auto result = SkMesh::MakeIndexed(spec, SkMesh::Mode::kTriangles, source, points * 4, first * 4 * sizeof(Vertex), indices, points * 6, 0,
                                        uniforms, {}, bounds);
      if (!result.mesh.isValid()) return false;
      canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), SkPaint());
      return true;
    };
    for (undrawn = 0; undrawn < count; undrawn += kMeshPoints)
      if (!draw(vertices, undrawn, std::min(kMeshPoints, count - undrawn))) break;
    undrawn = std::min(undrawn, count);
    if (!rings_drawn) {
      if (const auto rings = gpu_selection(direct, buffer, view.selected)) {
        const auto total = std::ranges::count_if(view.selected, [&](std::uint32_t i) { return i < cloud.size(); });
        rings_drawn = true;
        for (std::size_t first = 0; first < std::size_t(total) && rings_drawn; first += kMeshPoints)
          rings_drawn = draw(rings, first, std::min(kMeshPoints, std::size_t(total) - first));
      }
    }
  }
  if (undrawn < count) {
    // Raster canvas: the same projection on the CPU, batched disc draws in one layer: halo discs,
    // band discs, inner halo discs, then the open centres cleared.
    std::array<std::vector<SkPoint>, 3> bands;
    std::vector<SkPoint> all;
    for (std::size_t i = undrawn; i < count; ++i)
      if (const auto p = point_cloud_device(cloud, i, view)) {
        const SkPoint q = SkPoint::Make(float(p->x), float(p->y));
        all.push_back(q); bands[std::size_t(core::solve_point_cloud_band(cloud.points[i][3], view.warning, view.high))].push_back(q);
      }
    canvas.saveLayer(nullptr, nullptr);
    SkPaint paint; paint.setAntiAlias(true); paint.setStrokeCap(SkPaint::kRound_Cap);
    const auto discs = [&](float share, const std::vector<SkPoint>& points) { paint.setStrokeWidth(2 * share * radius); canvas.drawPoints(SkCanvas::kPoints_PointMode, points, paint); };
    paint.setColor4f(sk_color(palette.tracking_backing)); discs(1, all);
    const std::array<core::Color, 3> colors{palette.solve_good, palette.solve_warning, palette.solve_high};
    for (std::size_t b = 0; b < 3; ++b) { paint.setColor4f(sk_color(colors[b])); discs(kRingOut, bands[b]); }
    paint.setColor4f(sk_color(palette.tracking_backing)); discs(kRingIn, all);
    paint.setBlendMode(SkBlendMode::kClear); discs(kHaloIn, all);
    canvas.restore();
  }
  if (!rings_drawn) {
    // The selected tracks' landmarks: a ring in the marker colour over a halo (the reverse highlight of picking).
    SkPaint ring; ring.setAntiAlias(true); ring.setStyle(SkPaint::kStroke_Style);
    const float middle = .5f * (kSelectIn + kSelectOut) * radius;
    for (const auto& [width, color] : {std::pair{(kSelectHaloOut - kSelectHaloIn) * radius, palette.tracking_backing},
                                       std::pair{(kSelectOut - kSelectIn) * radius, palette.tracking_point}}) {
      ring.setStrokeWidth(width); ring.setColor4f(sk_color(color));
      SkPathBuilder path;
      for (const auto i : view.selected)
        if (const auto p = point_cloud_device(cloud, i, view)) path.addCircle(float(p->x), float(p->y), middle);
      canvas.drawPath(path.detach(), ring);
    }
  }
  canvas.restore();
  if (profile) {
    static double total{}, worst{}; static int frames{};
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    total += ms; worst = std::max(worst, ms);
    if (++frames == 120) {
      std::fprintf(stderr, "point cloud draw: %zu points, %zu rings (%s), mean %.3f ms, max %.3f ms\n", count, view.selected.size(),
                   undrawn < count ? "CPU" : "GPU mesh", total / frames, worst);
      total = worst = 0; frames = 0;
    }
  }
}
namespace detail {
sk_sp<SkMesh::IndexBuffer> solve_quad_indices(GrDirectContext* direct) {
  static const auto cpu = [] {
    std::vector<std::uint16_t> indices;
    indices.reserve(kSolveMeshQuads * 6);
    for (std::size_t quad = 0; quad < kSolveMeshQuads; ++quad) {
      const auto base = static_cast<std::uint16_t>(quad * 4);
      for (const int offset : {0, 1, 2, 0, 2, 3}) indices.push_back(static_cast<std::uint16_t>(base + offset));
    }
    return SkMeshes::MakeIndexBuffer(indices.data(), indices.size() * sizeof(std::uint16_t));
  }();
  struct Entry final { GrDirectContext::DirectContextID context; sk_sp<SkMesh::IndexBuffer> indices; };
  thread_local std::vector<Entry> cache;
  for (const auto& entry : cache) if (entry.context == direct->directContextID()) return entry.indices;
  auto indices = SkMeshes::CopyIndexBuffer(direct, cpu);
  if (!indices) return nullptr;
  if (cache.size() >= 4) cache.erase(cache.begin());
  cache.push_back({direct->directContextID(), indices});
  return indices;
}
void put_uniform(std::byte* data, const SkMeshSpecification& spec, const char* name, const float* values, std::size_t count) {
  if (const auto* uniform = spec.findUniform(name)) std::memcpy(data + uniform->offset, values, count * sizeof(float));
}
void put_solve_camera(std::byte* data, const SkMeshSpecification& spec, const PointCloudView& view) {
  // SkSL matrices are column-major.
  const auto& r = view.rotation;
  const std::array<float, 9> rotation{r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8]};
  const auto& h = view.homography;
  const std::array<float, 9> homography{float(h[0]), float(h[3]), float(h[6]), float(h[1]), float(h[4]), float(h[7]), float(h[2]), float(h[5]), float(h[8])};
  const std::array<float, 4> lens{view.focal, view.cx, view.cy, view.limit};
  const auto o = camera_lens_optics(core::LensModelKind(view.model), {view.k1, view.k2, view.k3, view.p1, view.p2});
  const std::array<float, 4> optics{o.output_scale, o.fov_tan, o.fish_norm, float(o.model)};
  const float projection = float(o.projection);
  put_uniform(data, spec, "rotation", rotation.data(), 9); put_uniform(data, spec, "centre", view.center.data(), 3);
  put_uniform(data, spec, "lens", lens.data(), 4); put_uniform(data, spec, "optics_k", o.k, 3); put_uniform(data, spec, "optics_p", o.p, 2);
  put_uniform(data, spec, "optics", optics.data(), 4); put_uniform(data, spec, "optics_projection", &projection, 1);
  put_uniform(data, spec, "homography", homography.data(), 9);
}
std::array<float, 4> premul_color(core::Color color) {
  const auto c = sk_color(color);
  return {c.fR * c.fA, c.fG * c.fA, c.fB * c.fA, c.fA};
}
} // namespace detail
} // namespace vecto::renderer
