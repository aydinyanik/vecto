#include "skia_scene_draw_internal.hpp"
#include "skia_blend_color_sksl.hpp"
#include "skia_blend_progress_sksl.hpp"
#include <mutex>

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkMeshGanesh.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <ranges>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

struct MeshVertex final {
  float position[2]{};
  float source_a[2]{};
  float source_b[2]{};
  float amount{};
};

struct ContourSamples final {
  std::vector<core::Point> local;
  std::vector<core::Point> board;
};

inline constexpr std::size_t kMinimumSweepRefinement = 4;
inline constexpr std::size_t kMaximumSweepRefinement = 32;
inline constexpr std::size_t kMaximumSweepVertices = 1048576;
inline constexpr std::size_t kMaximumMeshCacheBytes = 128U * 1024U * 1024U;

struct MeshSection final {
  sk_sp<SkMesh::VertexBuffer> vertices;
  sk_sp<SkMesh::IndexBuffer> indices;
  std::size_t vertex_count{};
  std::size_t index_count{};
  SkRect bounds = SkRect::MakeEmpty();
};

struct CachedGeometry final {
  std::uint64_t signature{};
  std::vector<MeshSection> sections;
  std::size_t bytes{};
  std::uint64_t sequence{};
};

sk_sp<SkMeshSpecification> smooth_blend_specification(core::BlendColorSpace space, bool longest_hue_route) {
  static std::array<sk_sp<SkMeshSpecification>, 12> specifications;
  static std::array<std::once_flag, 12> initialized;
  const auto index = static_cast<std::size_t>(space) * 2 + (longest_hue_route ? 1U : 0U);
  if (index >= specifications.size()) return {};
  std::call_once(initialized[index], [&] {
    using Attribute = SkMeshSpecification::Attribute;
    using Varying = SkMeshSpecification::Varying;
    static const Attribute attributes[] = {
        {Attribute::Type::kFloat2, offsetof(MeshVertex, position),
         SkString{"meshPosition"}},
        {Attribute::Type::kFloat2, offsetof(MeshVertex, source_a),
         SkString{"sourceA"}},
        {Attribute::Type::kFloat2, offsetof(MeshVertex, source_b),
         SkString{"sourceB"}},
        {Attribute::Type::kFloat, offsetof(MeshVertex, amount),
         SkString{"amount"}},
    };
    static const Varying varyings[] = {
        {Varying::Type::kFloat2, SkString{"sourceA"}},
        {Varying::Type::kFloat2, SkString{"sourceB"}},
        {Varying::Type::kFloat, SkString{"amount"}},
    };
    static constexpr char vertex_source[] = R"(
      Varyings main(const in Attributes attributes) {
        Varyings varyings;
        varyings.position = attributes.meshPosition;
        varyings.sourceA = attributes.sourceA;
        varyings.sourceB = attributes.sourceB;
        varyings.amount = attributes.amount;
        return varyings;
      })";
    const auto fragment_source = blend_color_sksl(space, longest_hue_route) + kBlendProgressSkSL + R"(
      uniform shader paintA;
      uniform shader paintB;
      uniform float opacityA;
      uniform float opacityB;
      uniform float preparedSolids;
      uniform float4 coordinatesA;
      uniform float4 coordinatesB;
      uniform float colorSpline;
      uniform float4 tangentA;
      uniform float4 tangentB;
      float2 main(const in Varyings varyings, out half4 color) {
        float t = blendFillProgress(clamp(varyings.amount, 0.0, 1.0));
        float4 result;
        if (preparedSolids > 0.5 && t > 0.0 && t < 1.0) {
          result = colorSpline > 0.5
              ? blendPreparedSpline(coordinatesA,coordinatesB,tangentA,tangentB,t)
              : blendPrepared(coordinatesA,coordinatesB,t);
        } else {
          result = blendColors(float4(paintA.eval(varyings.sourceA)),
              float4(paintB.eval(varyings.sourceB)),t);
        }
        color = half4(result * mix(opacityA,opacityB,t));
        return varyings.position;
      })";
    auto result = SkMeshSpecification::Make(
        attributes, sizeof(MeshVertex), varyings,
        SkString{vertex_source}, SkString{fragment_source.c_str()},
        SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification)
      std::fprintf(stderr, "Smooth Blend shader: %s\n", result.error.c_str());
    specifications[index] = std::move(result.specification);
  });
  return specifications[index];
}

const core::EvaluatedAppearanceEntry* single_fill(
    const core::DrawItem& item) noexcept {
  if (!item.appearance_layers.empty() || item.appearance_program.size() != 1)
    return nullptr;
  const auto& entry = item.appearance_program.front();
  return entry.kind == core::AppearanceEntryKind::fill ? &entry : nullptr;
}

ContourSamples sample_contour(const core::DrawItem& item,
                              core::AffineTransform board_inverse,
                              std::size_t count) {
  struct Segment final {
    core::PathVerb verb{};
    std::array<core::Point, 4> points{};
  };
  const auto& path = item.continuous_blend_path
      ? item.continuous_blend_path : item.path;
  ContourSamples output;
  if (!path || count < 3) return output;
  std::vector<Segment> segments;
  core::Point current{};
  for (const auto& element : path->elements) {
    if (element.verb == core::PathVerb::move) {
      current = element.points[0];
    } else if (element.verb == core::PathVerb::line) {
      segments.push_back({element.verb,
                          {current, element.points[0], {}, {}}});
      current = element.points[0];
    } else if (element.verb == core::PathVerb::quadratic) {
      segments.push_back({element.verb,
                          {current, element.points[0], element.points[1], {}}});
      current = element.points[1];
    } else if (element.verb == core::PathVerb::cubic) {
      segments.push_back({element.verb,
                          {current, element.points[0], element.points[1],
                           element.points[2]}});
      current = element.points[2];
    }
  }
  if (segments.empty() || count < segments.size()) return output;
  const auto evaluate = [](const Segment& segment, double t) {
    const double u = 1.0 - t;
    if (segment.verb == core::PathVerb::line)
      return core::Point{
          segment.points[0].x * u + segment.points[1].x * t,
          segment.points[0].y * u + segment.points[1].y * t};
    if (segment.verb == core::PathVerb::quadratic)
      return core::Point{
          u * u * segment.points[0].x + 2.0 * u * t * segment.points[1].x +
              t * t * segment.points[2].x,
          u * u * segment.points[0].y + 2.0 * u * t * segment.points[1].y +
              t * t * segment.points[2].y};
    return core::Point{
        u * u * u * segment.points[0].x +
            3.0 * u * u * t * segment.points[1].x +
            3.0 * u * t * t * segment.points[2].x +
            t * t * t * segment.points[3].x,
        u * u * u * segment.points[0].y +
            3.0 * u * u * t * segment.points[1].y +
            3.0 * u * t * t * segment.points[2].y +
            t * t * t * segment.points[3].y};
  };
  output.local.reserve(count);
  output.board.reserve(count);
  const auto local_to_board = core::compose(board_inverse, item.world_matrix);
  for (std::size_t index = 0; index < count; ++index) {
    const double coordinate = static_cast<double>(index) * segments.size() /
                              static_cast<double>(count);
    const auto segment = std::min<std::size_t>(
        static_cast<std::size_t>(coordinate), segments.size() - 1U);
    const auto local = evaluate(segments[segment], coordinate - segment);
    output.local.push_back(local);
    output.board.push_back(core::transform_point(local_to_board, local));
  }
  return output;
}

void hash_combine(std::uint64_t& hash, std::uint64_t value) noexcept {
  hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6U) + (hash >> 2U);
}

void hash_double(std::uint64_t& hash, double value) noexcept {
  hash_combine(hash, std::bit_cast<std::uint64_t>(value));
}

std::uint64_t geometry_signature(
    std::span<const core::DrawItem* const> ordered,
    core::AffineTransform board_inverse, std::size_t contour_samples,
    std::size_t sweep_refinement, bool reverse) noexcept {
  std::uint64_t result = 0xcbf29ce484222325ULL;
  hash_combine(result, contour_samples);
  hash_combine(result, sweep_refinement);
  hash_combine(result, reverse ? 1U : 0U);
  for (const auto value : {board_inverse.a, board_inverse.b, board_inverse.c,
                           board_inverse.d, board_inverse.tx, board_inverse.ty})
    hash_double(result, value);
  if (const auto* endpoints = ordered.front()->continuous_blend_endpoints.get()) {
    hash_combine(result, reinterpret_cast<std::uintptr_t>(endpoints->a.continuous_blend_path.get()));
    hash_combine(result, reinterpret_cast<std::uintptr_t>(endpoints->b.continuous_blend_path.get()));
  }
  for (const auto* item : ordered) {
    const auto& path = item->continuous_blend_path
        ? item->continuous_blend_path : item->path;
    hash_combine(result, reinterpret_cast<std::uintptr_t>(path.get()));
    for (const auto value : {item->world_matrix.a, item->world_matrix.b,
                             item->world_matrix.c, item->world_matrix.d,
                             item->world_matrix.tx, item->world_matrix.ty,
                             item->continuous_blend_parameter})
      hash_double(result, value);
  }
  return result;
}

template <typename T>
void set_uniform(const SkMeshSpecification& specification, SkData& data,
                 std::string_view name, const T& value) {
  const auto* uniform = specification.findUniform(name);
  if (!uniform || uniform->offset + sizeof(value) > data.size()) return;
  std::memcpy(static_cast<std::byte*>(data.writable_data()) + uniform->offset,
              &value, sizeof(value));
}

CachedGeometry build_geometry(
    SkCanvas& canvas, std::span<const core::DrawItem* const> ordered,
    core::AffineTransform board_inverse, std::size_t contour_samples,
    std::size_t sweep_refinement, bool reverse,
    std::uint64_t signature, SceneDrawMetrics& metrics) {
  std::vector<ContourSamples> slices;
  slices.reserve(ordered.size());
  for (const auto* item : ordered) {
    auto contour = sample_contour(
        *item, board_inverse, contour_samples);
    if (contour.board.size() != contour_samples) return {};
    slices.push_back(std::move(contour));
  }
  // Paint coordinates always come from the true sources, even when the sweep
  // covers only part of the transition.
  const auto* endpoints = ordered.front()->continuous_blend_endpoints.get();
  const auto endpoint_a = endpoints
      ? sample_contour(endpoints->a, board_inverse, contour_samples) : ContourSamples{};
  const auto endpoint_b = endpoints
      ? sample_contour(endpoints->b, board_inverse, contour_samples) : ContourSamples{};
  if (endpoints && (endpoint_a.local.size() != contour_samples ||
                    endpoint_b.local.size() != contour_samples)) return {};
  const auto& source_a = endpoints ? endpoint_a.local : slices.front().local;
  const auto& source_b = endpoints ? endpoint_b.local : slices.back().local;
  std::vector<std::vector<core::Point>> sweep;
  std::vector<double> amounts;
  sweep.reserve((slices.size() - 1U) * sweep_refinement + 1U);
  amounts.reserve(sweep.capacity());
  sweep.push_back(slices.front().board);
  amounts.push_back(ordered.front()->continuous_blend_parameter);
  for (std::size_t band = 0; band + 1U < slices.size(); ++band) {
    const auto& p0 = slices[band == 0 ? band : band - 1U].board;
    const auto& p1 = slices[band].board;
    const auto& p2 = slices[band + 1U].board;
    const auto& p3 = slices[band + 2U < slices.size() ? band + 2U
                                                       : band + 1U].board;
    const double left = ordered[band]->continuous_blend_parameter;
    const double right = ordered[band + 1U]->continuous_blend_parameter;
    const SmoothSweepSpacing spacing{
        band == 0 ? 0.0 : left - ordered[band - 1U]->continuous_blend_parameter,
        right - left,
        band + 2U == slices.size() ? 0.0 : ordered[band + 2U]->continuous_blend_parameter - right};
    for (std::size_t step = 1; step <= sweep_refinement; ++step) {
      const double amount = static_cast<double>(step) / sweep_refinement;
      std::vector<core::Point> row;
      row.reserve(contour_samples);
      for (std::size_t point = 0; point < contour_samples; ++point)
        row.push_back(smooth_sweep_point(
            p0[point], p1[point], p2[point], p3[point], amount, spacing));
      sweep.push_back(std::move(row));
      amounts.push_back(left + (right - left) * amount);
    }
  }
  // SkMesh indices are 16-bit. Keep full contour detail and subdivide the
  // sweep into retained sections sharing one exact boundary row instead of
  // rejecting a deformed contour or reducing it to separately painted copies.
  const auto bands_per_section = 65535U / contour_samples - 1U;
  if (bands_per_section == 0) return {};
  const auto section_count = (sweep.size() - 2U) / bands_per_section + 1U;
  CachedGeometry result;
  result.signature = signature;
  result.sections.reserve(section_count);
  for (std::size_t section = 0; section < section_count; ++section) {
    const auto section_index = reverse ? section_count - 1U - section : section;
    const auto first_row = section_index * bands_per_section;
    const auto rows = std::min(bands_per_section + 1U, sweep.size() - first_row);
    std::vector<MeshVertex> vertices;
    vertices.reserve(rows * contour_samples);
    float min_x = std::numeric_limits<float>::max();
    float min_y = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float max_y = std::numeric_limits<float>::lowest();
    for (std::size_t slice = first_row; slice < first_row + rows; ++slice) {
      const float amount = static_cast<float>(amounts[slice]);
      for (std::size_t point = 0; point < contour_samples; ++point) {
        const auto position = sweep[slice][point];
        const auto a = source_a[point];
        const auto b = source_b[point];
        vertices.push_back({{static_cast<float>(position.x), static_cast<float>(position.y)},
                            {static_cast<float>(a.x), static_cast<float>(a.y)},
                            {static_cast<float>(b.x), static_cast<float>(b.y)}, amount});
        min_x = std::min(min_x, static_cast<float>(position.x));
        min_y = std::min(min_y, static_cast<float>(position.y));
        max_x = std::max(max_x, static_cast<float>(position.x));
        max_y = std::max(max_y, static_cast<float>(position.y));
      }
    }
    std::vector<std::uint16_t> indices;
    indices.reserve((rows - 1U) * contour_samples * 6U);
    const auto append_band = [&](std::size_t lower) {
      const std::size_t upper = lower + 1U;
      for (std::size_t point = 0; point < contour_samples; ++point) {
        const std::size_t next = (point + 1U) % contour_samples;
        const auto a = static_cast<std::uint16_t>(lower * contour_samples + point);
        const auto b = static_cast<std::uint16_t>(lower * contour_samples + next);
        const auto c = static_cast<std::uint16_t>(upper * contour_samples + next);
        const auto d = static_cast<std::uint16_t>(upper * contour_samples + point);
        indices.insert(indices.end(), {a, b, c, a, c, d});
      }
    };
    if (reverse) {
      for (std::size_t band = rows - 1U; band > 0; --band) append_band(band - 1U);
    } else {
      for (std::size_t band = 0; band + 1U < rows; ++band) append_band(band);
    }
    auto vertex_buffer = SkMeshes::MakeVertexBuffer(
        vertices.data(), vertices.size() * sizeof(MeshVertex));
    auto index_buffer = SkMeshes::MakeIndexBuffer(
        indices.data(), indices.size() * sizeof(std::uint16_t));
    if (!vertex_buffer || !index_buffer) return {};
    if (auto* direct = GrAsDirectContext(canvas.recordingContext())) {
      auto gpu_vertices = SkMeshes::CopyVertexBuffer(direct, vertex_buffer);
      auto gpu_indices = SkMeshes::CopyIndexBuffer(direct, index_buffer);
      if (gpu_vertices && gpu_indices) {
        vertex_buffer = std::move(gpu_vertices);
        index_buffer = std::move(gpu_indices);
      }
    }
    result.bytes += vertices.size() * sizeof(MeshVertex) + indices.size() * sizeof(std::uint16_t);
    result.sections.push_back({std::move(vertex_buffer), std::move(index_buffer),
        vertices.size(), indices.size(), SkRect::MakeLTRB(min_x, min_y, max_x, max_y)});
  }
  return result;
}

struct BlendMeshCache final {
  std::unordered_map<std::string, CachedGeometry> entries;
  GrDirectContext* context{};
  std::uint64_t sequence{};
};
BlendMeshCache& blend_mesh_cache() { return render_caches().get<BlendMeshCache>(); }

CachedGeometry* retained_geometry(
    SkCanvas& canvas, const std::string& owner, std::uint64_t signature,
    std::span<const core::DrawItem* const> ordered,
    core::AffineTransform board_inverse, std::size_t contour_samples,
    std::size_t sweep_refinement, bool reverse,
    SceneDrawMetrics& metrics) {
  auto& [cache, cache_context, sequence] = blend_mesh_cache();
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (cache_context != direct) {
    cache.clear();
    cache_context = direct;
  }
  if (auto found = cache.find(owner);
      found != cache.end() && found->second.signature == signature) {
    found->second.sequence = ++sequence;
    ++metrics.smooth_blend_mesh_cache_hits;
    return &found->second;
  }
  auto built = build_geometry(
      canvas, ordered, board_inverse, contour_samples,
      sweep_refinement, reverse, signature, metrics);
  if (built.sections.empty()) return nullptr;
  built.sequence = ++sequence;
  auto [found, inserted] = cache.insert_or_assign(owner, std::move(built));
  std::size_t bytes{};
  for (const auto& [key, entry] : cache) bytes += entry.bytes;
  while (cache.size() > 64U || bytes > kMaximumMeshCacheBytes) {
    const auto oldest = std::ranges::min_element(
        cache, {}, [](const auto& entry) { return entry.second.sequence; });
    if (oldest == cache.end() || oldest->first == owner) break;
    bytes -= oldest->second.bytes;
    cache.erase(oldest);
  }
  return &found->second;
}

}  // namespace

void clear_blend_mesh_cache() noexcept { blend_mesh_cache() = {}; }

bool draw_smooth_blend_mesh(
    SkCanvas& canvas, std::span<const core::DrawItem> samples,
    core::AffineTransform board_inverse,
    const core::CanvasProjection& projection, double device_scale,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  if (samples.size() < 2 || !samples.front().continuous_blend_owner)
    return false;
  std::vector<const core::DrawItem*> ordered;
  ordered.reserve(samples.size());
  for (const auto& item : samples) {
    if (item.continuous_blend_owner != samples.front().continuous_blend_owner)
      return false;
    ordered.push_back(&item);
  }
  std::ranges::sort(ordered, {}, &core::DrawItem::continuous_blend_parameter);
  const auto* endpoints = ordered.front()->continuous_blend_endpoints.get();
  const auto* left_fill = single_fill(endpoints ? endpoints->a : *ordered.front());
  const auto* right_fill = single_fill(endpoints ? endpoints->b : *ordered.back());
  if (!left_fill || !right_fill) return false;
  auto paint_a = evaluated_fill_shader(*left_fill, quality, canvas);
  auto paint_b = evaluated_fill_shader(*right_fill, quality, canvas);
  const auto color_space = ordered.front()->blend_color_space;
  const auto longest_hue_route = ordered.front()->blend_longest_hue_route;
  auto specification = smooth_blend_specification(color_space, longest_hue_route);
  if (!paint_a || !paint_b || !specification) return false;
  ++metrics.smooth_blend_mesh_plans;
  if (!canvas.recordingContext()) return false;

  core::Rect world_bounds = ordered.front()->visual_bounds;
  for (const auto* item : ordered)
    world_bounds = core::united(world_bounds, item->visual_bounds);
  const double quality_scale = quality == core::EvaluationQuality::interactive
      ? 0.5 : 1.0;
  const double screen_perimeter = 2.0 * (world_bounds.width + world_bounds.height) *
      projection.scale * device_scale * quality_scale;
  // Rows only need to follow the curvature of the smooth_sweep_point
  // trajectories. Spacing them by on-screen row distance grew the rebuilt mesh
  // linearly with zoom and window size on every interactive edit.
  const auto tracked_points = [](const core::DrawItem& item) {
    const auto bounds = item.local_bounds;
    std::array<core::Point, 5> points{
        core::Point{bounds.x, bounds.y},
        core::Point{bounds.x + bounds.width, bounds.y},
        core::Point{bounds.x + bounds.width, bounds.y + bounds.height},
        core::Point{bounds.x, bounds.y + bounds.height},
        core::Point{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5}};
    for (auto& point : points) point = core::transform_point(item.world_matrix, point);
    return points;
  };
  std::vector<std::array<core::Point, 5>> tracks;
  tracks.reserve(ordered.size());
  for (const auto* item : ordered) tracks.push_back(tracked_points(*item));
  double largest_bend{};
  for (std::size_t band = 0; band + 1U < tracks.size(); ++band) {
    const bool first = band == 0;
    const bool last = band + 2U == tracks.size();
    const auto& p0 = tracks[first ? band : band - 1U];
    const auto& p1 = tracks[band];
    const auto& p2 = tracks[band + 1U];
    const auto& p3 = tracks[last ? band + 1U : band + 2U];
    for (std::size_t point = 0; point < p1.size(); ++point) {
      const core::Point chord{p2[point].x - p1[point].x, p2[point].y - p1[point].y};
      const core::Point m1 = first ? chord
          : core::Point{(p2[point].x - p0[point].x) * 0.5, (p2[point].y - p0[point].y) * 0.5};
      const core::Point m2 = last ? chord
          : core::Point{(p3[point].x - p1[point].x) * 0.5, (p3[point].y - p1[point].y) * 0.5};
      const core::Point b1{p1[point].x + m1.x / 3.0, p1[point].y + m1.y / 3.0};
      const core::Point b2{p2[point].x - m2.x / 3.0, p2[point].y - m2.y / 3.0};
      largest_bend = std::max({largest_bend,
          std::hypot(p1[point].x - 2.0 * b1.x + b2.x, p1[point].y - 2.0 * b1.y + b2.y),
          std::hypot(b1.x - 2.0 * b2.x + p2[point].x, b1.y - 2.0 * b2.y + p2[point].y)});
    }
  }
  // Wang's formula: uniform cubic subdivision count within a quarter pixel.
  constexpr double kSweepTolerancePixels = 0.25;
  const auto sweep_refinement = std::clamp<std::size_t>(
      static_cast<std::size_t>(std::ceil(std::sqrt(0.75 * largest_bend *
          projection.scale * device_scale * quality_scale / kSweepTolerancePixels))),
      kMinimumSweepRefinement, kMaximumSweepRefinement);
  const std::size_t refined_rows =
      (ordered.size() - 1U) * sweep_refinement + 1U;
  std::size_t minimum_samples = 32U;
  for (const auto* item : ordered) {
    const auto& path = item->continuous_blend_path
        ? item->continuous_blend_path : item->path;
    if (!path) return false;
    minimum_samples = std::max(minimum_samples,
        static_cast<std::size_t>(std::ranges::count_if(
            path->elements, [](const core::PathElement& element) {
              return element.verb != core::PathVerb::move &&
                     element.verb != core::PathVerb::close;
            })));
  }
  // The contour budget is independent of a single index buffer's capacity.
  // Dense deformer output must retain at least every canonical segment.
  const auto maximum_samples = std::min<std::size_t>(32767U, kMaximumSweepVertices / refined_rows);
  if (maximum_samples < minimum_samples) return false;
  const auto contour_samples = std::clamp<std::size_t>(
      static_cast<std::size_t>(std::ceil(screen_perimeter * 2.0)),
      minimum_samples, std::min(maximum_samples, std::max<std::size_t>(512U, minimum_samples)));
  const bool reverse = samples.front().continuous_blend_parameter >
      samples.back().continuous_blend_parameter;
  const auto signature = geometry_signature(
      ordered, board_inverse, contour_samples, sweep_refinement, reverse);
  auto* geometry = retained_geometry(
      canvas, samples.front().continuous_blend_owner->text(), signature,
      ordered, board_inverse, contour_samples, sweep_refinement,
      reverse, metrics);
  if (!geometry) return false;

  auto uniforms = SkData::MakeZeroInitialized(specification->uniformSize());
  if (!uniforms) return false;
  set_uniform(*specification, *uniforms, "opacityA",
              static_cast<float>(left_fill->opacity));
  set_uniform(*specification, *uniforms, "opacityB",
              static_cast<float>(right_fill->opacity));
  const auto& ramp = ordered.front()->continuous_blend_fill_progress;
  auto progress_shader = blend_progress_shader(ramp);
  if (!progress_shader) return false;
  set_uniform(*specification, *uniforms, "remapFill", ramp ? 1.0F : 0.0F);
  const bool solids = left_fill->material.type == core::FillMaterialType::solid &&
      right_fill->material.type == core::FillMaterialType::solid;
  set_uniform(*specification, *uniforms, "preparedSolids", solids ? 1.0F : 0.0F);
  if (solids) {
    const core::BlendColorInterpolator prepared{left_fill->color, right_fill->color, color_space, longest_hue_route};
    const auto floats = [](const std::array<double, 4>& values) {
      return std::array<float, 4>{static_cast<float>(values[0]),static_cast<float>(values[1]),
          static_cast<float>(values[2]),static_cast<float>(values[3])};
    };
    set_uniform(*specification, *uniforms, "coordinatesA", floats(prepared.a));
    set_uniform(*specification, *uniforms, "coordinatesB", floats(prepared.b));
    // Gradient paints keep the per-pixel linear path; only solids follow the spline.
    if (const auto& spline = ordered.front()->continuous_blend_color_spline) {
      set_uniform(*specification, *uniforms, "colorSpline", 1.0F);
      set_uniform(*specification, *uniforms, "tangentA", floats(spline->start));
      set_uniform(*specification, *uniforms, "tangentB", floats(spline->end));
    }
  }
  std::array<SkMesh::ChildPtr, 3> children;
  children[specification->findChild("paintA")->index] = paint_a;
  children[specification->findChild("paintB")->index] = paint_b;
  children[specification->findChild("fillProgress")->index] = progress_shader;
  std::vector<SkMesh> meshes;
  meshes.reserve(geometry->sections.size());
  for (const auto& section : geometry->sections) {
    auto result = SkMesh::MakeIndexed(specification, SkMesh::Mode::kTriangles,
        section.vertices, section.vertex_count, 0, section.indices, section.index_count, 0,
        uniforms, children, section.bounds);
    // Validate the entire sweep before painting so a failure cannot partially
    // draw it and then repeat it through the ordinary-copy fallback.
    if (!result.mesh.isValid()) return false;
    meshes.push_back(std::move(result.mesh));
  }
  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  for (std::size_t index = 0; index < meshes.size(); ++index) {
    canvas.drawMesh(meshes[index], SkBlender::Mode(SkBlendMode::kDst), paint);
    ++metrics.draw_calls;
    ++metrics.smooth_blend_mesh_draws;
    metrics.smooth_blend_mesh_vertices += geometry->sections[index].vertex_count;
  }
  return true;
}

core::Point smooth_sweep_point(core::Point p0, core::Point p1, core::Point p2, core::Point p3,
                               double amount, SmoothSweepSpacing spacing) noexcept {
  // Tangents follow the real spacing of the steps, because a cut sweep can end in
  // a sliver of a band that must not inherit the speed of a whole one.
  const double width = spacing.width;
  const double incoming = spacing.before > 0.0 ? width / (spacing.before + width) : 1.0;
  const double outgoing = spacing.after > 0.0 ? width / (width + spacing.after) : 1.0;
  const core::Point m1 = spacing.before > 0.0
      ? core::Point{(p2.x - p0.x) * incoming, (p2.y - p0.y) * incoming}
      : core::Point{p2.x - p1.x, p2.y - p1.y};
  const core::Point m2 = spacing.after > 0.0
      ? core::Point{(p3.x - p1.x) * outgoing, (p3.y - p1.y) * outgoing}
      : core::Point{p2.x - p1.x, p2.y - p1.y};
  const double u2 = amount * amount;
  const double u3 = u2 * amount;
  const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0;
  const double h10 = u3 - 2.0 * u2 + amount;
  const double h01 = -2.0 * u3 + 3.0 * u2;
  const double h11 = u3 - u2;
  return {h00 * p1.x + h10 * m1.x + h01 * p2.x + h11 * m2.x,
          h00 * p1.y + h10 * m1.y + h01 * p2.y + h11 * m2.y};
}

}  // namespace vecto::renderer::detail
