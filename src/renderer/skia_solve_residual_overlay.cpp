// The camera solve's residual overlay (TRACK-004 T4c; spec 11.5).
#include "vecto/platform/environment.hpp"
#include "skia_solve_residual_overlay.hpp"
#include "canvas_background_palette.hpp"
#include "skia_lens_optics.hpp"
#include "skia_solve_cloud_overlay.hpp"
#include "skia_solve_mesh.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/playback_cache.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathEffect.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkMeshGanesh.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace vecto::renderer {
namespace {
// A line's four corners: code 0 (observed end, left), 1 (far end, left), 2 (far end, right), 3 (observed end, right);
// plus 4 for an observation the solve rejected as an outlier (drawn thin).
struct Vertex { float x, y, z, tx, ty, corner; };
sk_sp<SkMeshSpecification> specification(const sk_sp<SkColorSpace>& space) {
  struct Cached final { sk_sp<SkColorSpace> space; sk_sp<SkMeshSpecification> spec; };
  thread_local std::vector<Cached> cache;
  for (const auto& entry : cache) if (SkColorSpace::Equals(entry.space.get(), space.get())) return entry.spec;
  using A = SkMeshSpecification::Attribute;
  using V = SkMeshSpecification::Varying;
  const A attributes[] = {
    {A::Type::kFloat3, offsetof(Vertex, x), SkString("xyz")},
    {A::Type::kFloat2, offsetof(Vertex, tx), SkString("tracked")},
    {A::Type::kFloat, offsetof(Vertex, corner), SkString("corner")}};
  const V varyings[] = {{V::Type::kFloat, SkString("across")}, {V::Type::kFloat, SkString("along")}, {V::Type::kFloat, SkString("span")},
                        {V::Type::kFloat, SkString("flags")}, {V::Type::kHalf4, SkString("tint")}};
  // The landmark through the frame's camera and the solve's lens (as the point cloud's program), the
  // residual from the tracked position magnified, both ends through the plate homography; a quad around
  // the device segment, at most `cap` device px long (a clamped one is wide enough for its arrowhead).
  // The band is the drawn residual's (source px). `flags`: 1 thin (outlier), + 2 clamped.
  const std::string vertex = R"(
    uniform float3x3 rotation; uniform float3 centre; uniform float4 lens; uniform float3 optics_k; uniform float2 optics_p;
    uniform float4 optics; uniform float optics_projection; uniform float3x3 homography;
    uniform float halo; uniform float magnify; uniform float cap; uniform float warning; uniform float high; uniform float mode;
    uniform float4 good; uniform float4 warn; uniform float4 bad; uniform float4 off;
  )" + std::string(detail::lens_optics_sksl()) + R"(
    Varyings main(const in Attributes a) {
      Varyings v;
      float3 c = rotation * (a.xyz - centre);
      float2 x = c.xy / max(c.z, 1e-9);
      float u = dot(x, x);
      LensOptics s; s.k = optics_k; s.p = optics_p; s.influence = 1; s.outputScale = optics.x; s.fovTan = optics.y;
      s.fishNorm = optics.z; s.model = int(optics.w); s.projection = int(optics_projection);
      float2 raw = lens.yz + lens.x * lensOptical(x, s).q;
      float2 d = raw - a.tracked;
      float r = length(d);
      float3 h0 = homography * float3(a.tracked, 1);
      float3 h1 = homography * float3(a.tracked + magnify * d, 1);
      bool hidden = c.z <= 1e-9 || u >= lens.w || h0.z <= 1e-12 || h1.z <= 1e-12;
      float2 p0 = h0.xy / h0.z;
      float2 p1 = h1.xy / h1.z;
      float2 e = p1 - p0;
      float len = length(e);
      float2 dir = len > 1e-4 ? e / len : float2(1, 0);
      float clamped = cap > 0 && len > cap ? 1 : 0;
      len = clamped > 0.5 ? cap : len;
      p1 = p0 + dir * len;
      float2 n = float2(-dir.y, dir.x);
      float thin = a.corner > 3.5 ? 1 : 0;
      float corner = a.corner - 4 * thin;
      float farEnd = (corner > 0.5 && corner < 2.5) ? 1 : 0;
      float side = corner > 1.5 ? 1 : -1;
      // The quad reaches one pixel beyond the drawn width and the square caps (their anti-aliased edges), and
      // across the arrowhead of a clamped line.
      float reach = halo + 1;
      float wide = clamped > 0.5 ? 2.6 * halo + 1 : reach;
      v.across = side * wide;
      v.along = farEnd * len + (farEnd * 2 - 1) * reach;
      v.span = len;
      v.flags = thin + 2 * clamped;
      v.position = hidden ? float2(-1e7, -1e7) : mix(p0, p1, farEnd) + n * side * wide + dir * (farEnd * 2 - 1) * reach;
      v.tint = half4(mode > 0.5 ? off : r > high ? bad : r > warning ? warn : good);
      return v;
    })";
  const std::string fragment = R"(
    uniform float halo; uniform float inner; uniform float mode; uniform float4 backing;
    float2 main(const in Varyings v, out half4 color) {
      // An outlier's line is thin (the solve ignores it); mode 1 (disabled since the solve) dashes it, mode 2
      // (edited since the solve) dots it, both in the marker colour. A clamped line (longer than the screen cap)
      // ends in a solid arrowhead at the cap, its body stopping half way into the head.
      float clampedEnd = v.flags > 1.5 ? 1 : 0;
      float thin = v.flags - 2 * clampedEnd > 0.5 ? 1 : 0;
      float h = thin > 0.5 ? 0.6 * halo : halo;
      float i = thin > 0.5 ? 0.5 * inner : inner;
      float d = abs(v.across);
      float head = 3 * h, headWidth = 1.6 * h, rim = h - i;
      float body = v.span - clampedEnd * 0.5 * head;
      float beyond = max(max(-v.along, v.along - body), 0.0);
      half haloAlpha = half(clamp(h - d + 0.5, 0, 1) * clamp(h - beyond + 0.5, 0, 1));
      half lineAlpha = half(clamp(i - d + 0.5, 0, 1) * clamp(i - beyond + 0.5, 0, 1));
      if (mode > 0.5 && mode < 1.5 && fract(max(v.along, 0.0) / (4.5 * halo)) > 0.55) lineAlpha = 0;
      if (mode > 1.5 && fract(max(v.along, 0.0) / (2.5 * halo)) > 0.4) lineAlpha = 0;
      if (clampedEnd > 0.5) {
        float t = v.span - v.along;  // back from the tip
        half headLine = half(clamp(headWidth * t / head - d + 0.5, 0, 1) * clamp(t + 0.5, 0, 1) * clamp(head - t + 0.5, 0, 1));
        half headHalo = half(clamp(headWidth * (t + rim) / head + rim - d + 0.5, 0, 1) * clamp(t + rim + 0.5, 0, 1) *
                             clamp(head + rim - t + 0.5, 0, 1));
        lineAlpha = max(lineAlpha, headLine);
        haloAlpha = max(haloAlpha, headHalo);
      }
      color = mix(half4(backing), v.tint, lineAlpha) * haloAlpha;
      return v.position;
    })";
  auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings, SkString(vertex.c_str()), SkString(fragment.c_str()), space,
                                          kPremul_SkAlphaType);
  if (!result.specification) throw std::runtime_error(std::string("Residual mesh: ") + result.error.c_str());
  cache.push_back({space, result.specification});
  return result.specification;
}
bool finite(const std::array<float, 2>& p) noexcept { return std::isfinite(p[0]) && std::isfinite(p[1]); }
std::array<double, 3> landmark(const core::SolveResiduals& residuals, std::size_t entry) {
  const auto& errors = *residuals.errors;
  return errors.solve->tracks[errors.entries[entry].record].position;
}
} // namespace

struct SolveResidualBuffer::Lines final {
  sk_sp<SkMesh::VertexBuffer> cpu;
  std::vector<std::uint32_t> offsets;   // per camera + 1: its drawn lines
  std::vector<std::uint32_t> entries;   // per drawn line: the entry it shows
  std::size_t bytes{};
  std::shared_ptr<void> memory;         // the vertices' reservation in the shared RAM ledger
  bool refused{};                       // the ledger refused them: nothing is drawn
};
namespace {
// Lines for the entries `pick` yields per camera (finite observed position and landmark only), their vertex bytes
// reserved in the shared RAM ledger first.
template <class Pick> std::shared_ptr<const SolveResidualBuffer::Lines> make_lines(const core::SolveResiduals& residuals, Pick pick) {
  auto lines = std::make_shared<SolveResidualBuffer::Lines>();
  const auto cameras = residuals.errors->frames.size();
  const auto drawable = [&](std::uint32_t e) {
    const auto& t = residuals.tracked[e];
    const auto p = landmark(residuals, e);
    return finite(t) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
  };
  std::size_t count{};
  for (std::size_t c = 0; c < cameras; ++c) pick(c, [&](std::uint32_t e) { count += drawable(e); });
  if (count) {
    lines->memory = core::PlaybackCache::instance().reserve(count * kSolveResidualLineBytes, false);
    if (!lines->memory) { lines->refused = true; return lines; }
  }
  lines->offsets.assign(cameras + 1, 0);
  lines->entries.reserve(count);
  std::vector<Vertex> vertices;
  vertices.reserve(4 * count);
  for (std::size_t c = 0; c < cameras; ++c) {
    pick(c, [&](std::uint32_t e) {
      if (!drawable(e)) return;
      const auto& t = residuals.tracked[e];
      const auto p = landmark(residuals, e);
      const float flag = residuals.errors->entries[e].inlier ? 0.f : 4.f;
      for (int corner = 0; corner < 4; ++corner) vertices.push_back({float(p[0]), float(p[1]), float(p[2]), t[0], t[1], float(corner) + flag});
      lines->entries.push_back(e);
    });
    lines->offsets[c + 1] = std::uint32_t(lines->entries.size());
  }
  static_assert(4 * sizeof(Vertex) == kSolveResidualLineBytes);
  if (!vertices.empty()) lines->cpu = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
  lines->bytes = sizeof(SolveResidualBuffer::Lines) + vertices.size() * sizeof(Vertex) + (lines->offsets.capacity() + lines->entries.capacity()) * sizeof(std::uint32_t);
  return lines;
}
} // namespace

SolveResidualBuffer::SolveResidualBuffer(std::shared_ptr<const core::SolveResiduals> residuals, std::shared_ptr<const core::SolveResidualMarks> disabled,
                                         std::shared_ptr<const core::SolveResidualMarks> edited, const SolveResidualBuffer* reuse)
    : residuals_(std::move(residuals)), disabled_(std::move(disabled)), edited_(std::move(edited)) {
  if (!residuals_ || !residuals_->errors) throw std::invalid_argument("SolveResidualBuffer needs residuals");
  if (reuse && reuse->residuals_ == residuals_) lines_ = reuse->lines_;
  else lines_ = make_lines(*residuals_, [&](std::size_t c, const auto& add) {
    const auto& frame = residuals_->errors->frames[c];
    for (std::uint32_t e = frame.first; e < frame.first + frame.count; ++e) add(e);
  });
  const auto marks = [&](const std::shared_ptr<const core::SolveResidualMarks>& set, const std::shared_ptr<const Lines>& old,
                         const std::shared_ptr<const core::SolveResidualMarks>& old_marks) -> std::shared_ptr<const Lines> {
    if (!set || set->entries.empty() || lines_->refused) return nullptr;
    if (old && old_marks && *old_marks == *set) return old;
    return make_lines(*residuals_, [&](std::size_t c, const auto& add) { for (const auto e : set->on(c)) add(e); });
  };
  const bool same = reuse && reuse->residuals_ == residuals_;
  disabled_lines_ = marks(disabled_, same ? reuse->disabled_lines_ : nullptr, same ? reuse->disabled_ : nullptr);
  edited_lines_ = marks(edited_, same ? reuse->edited_lines_ : nullptr, same ? reuse->edited_ : nullptr);
}
SolveResidualBuffer::~SolveResidualBuffer() = default;
const std::shared_ptr<const SolveResidualBuffer::Lines>& SolveResidualBuffer::lines(SolveResidualSet set) const noexcept {
  return set == SolveResidualSet::disabled ? disabled_lines_ : set == SolveResidualSet::edited ? edited_lines_ : lines_;
}
bool SolveResidualBuffer::refused() const noexcept { return lines_ && lines_->refused; }
std::span<const std::uint32_t> SolveResidualBuffer::drawn(std::size_t camera, SolveResidualSet which) const noexcept {
  const auto& set = lines(which);
  if (!set || camera + 1 >= set->offsets.size()) return {};
  return std::span<const std::uint32_t>(set->entries).subspan(set->offsets[camera], set->offsets[camera + 1] - set->offsets[camera]);
}
std::size_t SolveResidualBuffer::bytes() const noexcept {
  return sizeof(*this) + (lines_ ? lines_->bytes : 0) + (disabled_lines_ ? disabled_lines_->bytes : 0) + (edited_lines_ ? edited_lines_->bytes : 0);
}

std::optional<core::Point> solve_residual_reprojected(const core::SolveResiduals& residuals, std::size_t entry, const PointCloudView& view) noexcept {
  if (entry >= residuals.tracked.size()) return std::nullopt;
  return solve_view_source(view, landmark(residuals, entry));
}
std::optional<SolveResidualSegment> solve_residual_device(const core::SolveResiduals& residuals, std::size_t entry, const PointCloudView& view,
                                                          float magnify, float cap) noexcept {
  const auto raw = solve_residual_reprojected(residuals, entry, view);
  if (!raw || !finite(residuals.tracked[entry])) return std::nullopt;
  const core::Point tracked{residuals.tracked[entry][0], residuals.tracked[entry][1]};
  const auto a = solve_view_device(view, tracked);
  const auto b = solve_view_device(view, {tracked.x + magnify * (raw->x - tracked.x), tracked.y + magnify * (raw->y - tracked.y)});
  if (!a || !b) return std::nullopt;
  // The screen cap, as the mesh program cuts it (float precision there).
  const double length = std::hypot(b->x - a->x, b->y - a->y);
  if (cap > 0 && length > double(cap))
    return SolveResidualSegment{*a, {a->x + (b->x - a->x) * double(cap) / length, a->y + (b->y - a->y) * double(cap) / length}, true};
  return SolveResidualSegment{*a, *b};
}

namespace {
// GPU copies of line vertices, on the drawing thread: one upload per line set and context, a few kept, each
// reserved in the shared GPU budget (refused: none, and the frame's lines are drawn on the CPU).
struct GpuLines final {
  std::weak_ptr<const SolveResidualBuffer::Lines> lines;
  GrDirectContext::DirectContextID context;
  sk_sp<SkMesh::VertexBuffer> vertices;
  std::shared_ptr<void> memory;
};
thread_local std::vector<GpuLines> gpu_cache;
struct HeatImage final { std::weak_ptr<const core::SolveResiduals> residuals; std::array<core::Color, 3> colors; sk_sp<SkImage> image; };
thread_local std::vector<HeatImage> heat_cache;
sk_sp<SkMesh::VertexBuffer> gpu_lines(GrDirectContext* direct, const std::shared_ptr<const SolveResidualBuffer::Lines>& lines) {
  std::erase_if(gpu_cache, [](const GpuLines& entry) { return entry.lines.expired(); });
  for (const auto& entry : gpu_cache)
    if (entry.context == direct->directContextID() && !entry.lines.owner_before(lines) && !lines.owner_before(entry.lines)) return entry.vertices;
  const auto bytes = lines->cpu ? lines->cpu->size() : 0;
  auto memory = core::PlaybackCache::instance().reserve(bytes, false, true);
  if (!memory) return nullptr;
  auto vertices = SkMeshes::CopyVertexBuffer(direct, lines->cpu);
  if (!vertices) return nullptr;
  if (gpu_cache.size() >= 4) gpu_cache.erase(gpu_cache.begin());
  gpu_cache.push_back({lines, direct->directContextID(), vertices, std::move(memory)});
  return vertices;
}
// The heat colour of a cell's mean error: the point cloud's bands blended (good up to half the warning
// threshold, towards warning at it, towards high at the high threshold).
core::Color heat_color(float mean, float warning, float high, const CanvasBackgroundPalette& palette) {
  const auto mix = [](core::Color a, core::Color b, float t) {
    const double u = std::clamp(double(t), 0., 1.);
    return core::Color{a.red + (b.red - a.red) * u, a.green + (b.green - a.green) * u, a.blue + (b.blue - a.blue) * u, 1.};
  };
  if (mean <= .5f * warning) return palette.solve_good;
  if (mean <= warning) return mix(palette.solve_good, palette.solve_warning, (mean - .5f * warning) / (.5f * warning));
  return mix(palette.solve_warning, palette.solve_high, (mean - warning) / std::max(1e-6f, high - warning));
}
sk_sp<SkImage> heat_image(const core::SolveResiduals& residuals, const std::shared_ptr<const core::SolveResiduals>& shared, float warning, float high,
                          const CanvasBackgroundPalette& palette) {
  std::erase_if(heat_cache, [](const HeatImage& entry) { return entry.residuals.expired(); });
  const std::array<core::Color, 3> colors{palette.solve_good, palette.solve_warning, palette.solve_high};
  for (const auto& entry : heat_cache)
    if (!entry.residuals.owner_before(shared) && !shared.owner_before(entry.residuals) && entry.colors == colors) return entry.image;
  if (!residuals.columns || !residuals.rows) return nullptr;
  constexpr float kAlpha = .45f; // the plate stays readable under the heat
  std::vector<std::uint32_t> pixels(std::size_t(residuals.columns) * residuals.rows, 0);
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    if (!residuals.heat_count[i]) continue;
    const auto c = heat_color(residuals.heat[i], warning, high, palette);
    const auto p = [&](double v) { return std::uint32_t(std::clamp(std::lround(std::clamp(v, 0., 1.) * 255. * kAlpha), 0L, 255L)); };
    pixels[i] = p(c.red) | (p(c.green) << 8) | (p(c.blue) << 16) | (std::uint32_t(std::lround(255 * kAlpha)) << 24);
  }
  const auto info = SkImageInfo::Make(int(residuals.columns), int(residuals.rows), kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
  auto image = SkImages::RasterFromData(info, SkData::MakeWithCopy(pixels.data(), pixels.size() * 4), residuals.columns * 4);
  if (heat_cache.size() >= 2) heat_cache.erase(heat_cache.begin());
  heat_cache.push_back({shared, colors, image});
  return image;
}
} // namespace

void release_solve_residual_caches() {
  std::erase_if(gpu_cache, [](const GpuLines& entry) { return entry.lines.expired(); });
  std::erase_if(heat_cache, [](const HeatImage& entry) { return entry.residuals.expired(); });
}

void draw_solve_residuals(SkCanvas& canvas, const SolveResidualBuffer& buffer, const SolveResidualView& view, const CanvasBackgroundPalette& palette,
                          double device_scale) {
  const auto& residuals = buffer.residuals();
  const auto& camera = view.camera;
  if (!view.lines && !view.heat) return;
  // VECTO_TRACKING_PROFILE: CPU time recording the residual draw (the GPU work is asynchronous).
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  const auto began = std::chrono::steady_clock::now();
  bool gpu = true;
  // The residuals live on the footage: nothing is drawn outside the plate.
  canvas.save();
  if (camera.plate) {
    SkPathBuilder plate;
    plate.moveTo(float((*camera.plate)[0].x), float((*camera.plate)[0].y));
    for (std::size_t i = 1; i < 4; ++i) plate.lineTo(float((*camera.plate)[i].x), float((*camera.plate)[i].y));
    plate.close();
    canvas.clipPath(plate.detach(), true);
  }
  if (view.heat)
    if (const auto image = heat_image(residuals, buffer.shared(), camera.warning, camera.high, palette)) {
      const auto& h = camera.homography;
      canvas.save();
      canvas.concat(SkMatrix::MakeAll(float(h[0]), float(h[1]), float(h[2]), float(h[3]), float(h[4]), float(h[5]), float(h[6]), float(h[7]), float(h[8])));
      const float side = residuals.cell;
      canvas.drawImageRect(image, SkRect::MakeWH(float(residuals.columns) * side, float(residuals.rows) * side), SkSamplingOptions(SkFilterMode::kNearest));
      canvas.restore();
    }
  const auto& lines = buffer.lines();
  const auto range = [&](const SolveResidualBuffer::Lines& set) -> std::pair<std::size_t, std::size_t> {
    if (view.frame + 1 >= set.offsets.size()) return {0, 0};
    return {set.offsets[view.frame], set.offsets[view.frame + 1]};
  };
  if (view.lines && lines && !lines->refused) {
    const float halo = solve_residual_halo(device_scale), inner = solve_residual_core(device_scale), cap = solve_residual_cap(device_scale);
    auto* direct = canvas.recordingContext() ? canvas.recordingContext()->asDirectContext() : nullptr;
    const auto indices = direct ? detail::solve_quad_indices(direct) : nullptr;
    const auto draw_set = [&](const std::shared_ptr<const SolveResidualBuffer::Lines>& set, SolveResidualSet kind) {
      const auto [first, last] = range(*set);
      if (first >= last) return true;
      const auto vertices = indices && set->cpu ? gpu_lines(direct, set) : nullptr;
      if (!vertices) return false;
      const auto spec = specification(SkColorSpace::MakeSRGB());
      auto uniforms = SkData::MakeZeroInitialized(spec->uniformSize());
      auto* data = static_cast<std::byte*>(uniforms->writable_data());
      detail::put_solve_camera(data, *spec, camera);
      const float mode = float(kind);
      auto off = detail::premul_color(palette.tracking_point);
      for (auto& v : off) v *= .85f;
      const auto good = detail::premul_color(palette.solve_good), warn = detail::premul_color(palette.solve_warning),
                 bad = detail::premul_color(palette.solve_high), backing = detail::premul_color(palette.tracking_backing);
      detail::put_uniform(data, *spec, "halo", &halo, 1); detail::put_uniform(data, *spec, "inner", &inner, 1);
      detail::put_uniform(data, *spec, "magnify", &view.magnify, 1); detail::put_uniform(data, *spec, "mode", &mode, 1);
      detail::put_uniform(data, *spec, "cap", &cap, 1);
      detail::put_uniform(data, *spec, "warning", &camera.warning, 1); detail::put_uniform(data, *spec, "high", &camera.high, 1);
      detail::put_uniform(data, *spec, "good", good.data(), 4); detail::put_uniform(data, *spec, "warn", warn.data(), 4);
      detail::put_uniform(data, *spec, "bad", bad.data(), 4); detail::put_uniform(data, *spec, "off", off.data(), 4);
      detail::put_uniform(data, *spec, "backing", backing.data(), 4);
      const auto bounds = canvas.getLocalClipBounds();  // overlay space, also under a rotated view
      for (auto at = first; at < last; at += detail::kSolveMeshQuads) {
        const auto n = std::min(detail::kSolveMeshQuads, last - at);
        auto result = SkMesh::MakeIndexed(spec, SkMesh::Mode::kTriangles, vertices, n * 4, at * 4 * sizeof(Vertex), indices, n * 6, 0, uniforms, {}, bounds);
        if (!result.mesh.isValid()) return false;
        canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), SkPaint());
      }
      return true;
    };
    const auto cpu_set = [&](const SolveResidualBuffer::Lines& set, SolveResidualSet kind) {
      // Raster canvas: the frame's lines projected on the CPU with the same model, halo then band (in one layer,
      // so overlapping halos never cover a neighbour's band).
      const auto [first, last] = range(set);
      struct Line final { SkPoint a, b; int band; bool thin, clamped; };
      std::vector<Line> drawn;
      for (auto i = first; i < last; ++i) {
        const auto e = set.entries[i];
        const auto segment = solve_residual_device(residuals, e, camera, view.magnify, cap);
        const auto raw = solve_residual_reprojected(residuals, e, camera);
        if (!segment || !raw) continue;
        const auto r = std::hypot(raw->x - double(residuals.tracked[e][0]), raw->y - double(residuals.tracked[e][1]));
        drawn.push_back({SkPoint::Make(float(segment->tracked.x), float(segment->tracked.y)), SkPoint::Make(float(segment->end.x), float(segment->end.y)),
                         core::solve_point_cloud_band(float(r), camera.warning, camera.high), !residuals.errors->entries[e].inlier,
                         segment->clamped});
      }
      // A clamped line's arrowhead, the mesh program's shapes: the head a triangle (tip at the cap, `length` long,
      // `width` half wide at its base); its halo that triangle grown by `grow` (a blunt tip `grow` beyond it). The
      // body stops half way into the head.
      const auto head = [&](const Line& line, float grow) {
        const float h = halo * (line.thin ? .6f : 1.f), length = 3 * h, width = 1.6f * h;
        const auto dir = line.b - line.a;
        const float n = dir.length();
        const SkVector u = n > 1e-4f ? SkVector::Make(dir.fX / n, dir.fY / n) : SkVector::Make(1, 0), side = SkVector::Make(-u.fY, u.fX);
        const float base = width * (length + 2 * grow) / length + grow;
        SkPathBuilder path;
        path.moveTo(line.b + u * grow + side * grow);
        path.lineTo(line.b - u * (length + grow) + side * base); path.lineTo(line.b - u * (length + grow) - side * base);
        path.lineTo(line.b + u * grow - side * grow);
        path.close();
        return path.detach();
      };
      const auto body_end = [&](const Line& line) {
        if (!line.clamped) return line.b;
        auto dir = line.b - line.a;
        const float n = dir.length(), back = 1.5f * halo * (line.thin ? .6f : 1.f);
        return n > back ? line.b - dir * (back / n) : line.a;
      };
      SkPaint paint; paint.setAntiAlias(true); paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeCap(SkPaint::kSquare_Cap);
      paint.setColor4f(sk_color(palette.tracking_backing));
      for (const auto& line : drawn) { paint.setStrokeWidth(2 * halo * (line.thin ? .6f : 1.f)); canvas.drawLine(line.a, body_end(line), paint); }
      {
        SkPaint fill = paint; fill.setStyle(SkPaint::kFill_Style);
        for (const auto& line : drawn) if (line.clamped) canvas.drawPath(head(line, (halo - inner) * (line.thin ? .6f : 1.f)), fill);
      }
      if (kind != SolveResidualSet::lines) {
        const float dash[] = {2.475f * halo, 2.025f * halo}, dot[] = {1.f * halo, 1.5f * halo};
        paint.setPathEffect(kind == SolveResidualSet::disabled ? SkDashPathEffect::Make(dash, 0) : SkDashPathEffect::Make(dot, 0));
        paint.setColor4f(sk_color(palette.tracking_point));
      }
      const std::array<core::Color, 3> colors{palette.solve_good, palette.solve_warning, palette.solve_high};
      for (const auto& line : drawn) {
        paint.setStrokeWidth(2 * inner * (line.thin ? .5f : 1.f));
        if (kind == SolveResidualSet::lines) paint.setColor4f(sk_color(colors[std::size_t(line.band)]));
        canvas.drawLine(line.a, body_end(line), paint);
        if (line.clamped) {
          SkPaint fill = paint; fill.setStyle(SkPaint::kFill_Style); fill.setPathEffect(nullptr);
          canvas.drawPath(head(line, 0), fill);
        }
      }
    };
    for (const auto kind : {SolveResidualSet::lines, SolveResidualSet::disabled, SolveResidualSet::edited})
      if (const auto& set = buffer.lines(kind); set && !draw_set(set, kind)) { cpu_set(*set, kind); gpu = false; }
  }
  canvas.restore();
  if (profile) {
    static double total{}, worst{}; static int frames{};
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    total += ms; worst = std::max(worst, ms);
    if (++frames == 120) {
      std::fprintf(stderr, "residual draw: %zu lines on the frame, heat %s (%s), mean %.3f ms, max %.3f ms\n", buffer.drawn(view.frame).size(),
                   view.heat ? "on" : "off", gpu ? "GPU mesh" : "CPU", total / frames, worst);
      total = worst = 0; frames = 0;
    }
  }
}
} // namespace vecto::renderer
