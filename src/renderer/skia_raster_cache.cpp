#include "skia_working_color.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_surface_pool.hpp"
#include "skia_particle_batch.hpp"
#include "skia_adapter_conversions.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkRSXform.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer {
namespace {

std::uint64_t scalar_bits(double value) noexcept {
  std::uint64_t result{};
  static_assert(sizeof(result) == sizeof(value));
  std::memcpy(&result, &value, sizeof(result));
  return result;
}

struct RasterKey final {
  const core::CanonicalPath* path{};
  std::array<std::uint64_t, 4> linear{};
  std::uint64_t device_scale{};
  std::array<std::uint64_t, 7> color{};
  std::uint32_t alpha{};
  std::array<std::uint64_t, 5> stroke{};
  std::string batch_owner;
  friend bool operator==(const RasterKey&, const RasterKey&) = default;
};

struct RasterKeyHash final {
  std::size_t operator()(const RasterKey& key) const noexcept {
    std::size_t value = std::hash<const void*>{}(key.path);
    const auto mix = [&](std::uint64_t part) {
      value ^= std::hash<std::uint64_t>{}(part) + 0x9e3779b97f4a7c15ULL +
          (value << 6U) + (value >> 2U);
    };
    for (const auto part : key.linear) mix(part);
    mix(key.device_scale);
    for (auto channel : key.color) mix(channel);
    mix(key.alpha);
    for (auto part : key.stroke) mix(part);
    if (!key.batch_owner.empty()) mix(std::hash<std::string>{}(key.batch_owner));
    return value;
  }
};

struct RasterEntry final {
  std::weak_ptr<const core::CanonicalPath> owner;
  sk_sp<SkImage> image;
  double origin_x{};
  double origin_y{};
  std::size_t bytes{};
  std::uint64_t sequence{};
  detail::ReusableSurfacePool::Lease backing;
  std::vector<std::weak_ptr<const core::CanonicalPath>> members;
};

RasterKey solid_key(const core::CanonicalPath* source, const SkMatrix& matrix,
                    core::Color color, float alpha, double device_scale) {
  std::uint32_t alpha_bits{};
  static_assert(sizeof(alpha_bits) == sizeof(alpha));
  std::memcpy(&alpha_bits, &alpha, sizeof(alpha_bits));
  return {source,
      {scalar_bits(matrix.getScaleX()), scalar_bits(matrix.getSkewX()),
       scalar_bits(matrix.getSkewY()), scalar_bits(matrix.getScaleY())},
      scalar_bits(device_scale),
      {scalar_bits(color.red), scalar_bits(color.green), scalar_bits(color.blue),
        scalar_bits(color.alpha), static_cast<std::uint64_t>(color.space), scalar_bits(color.black),
        core::color_context_identity(color)}, alpha_bits};
}

}  // namespace

struct TextRasterCache::Impl final {
  explicit Impl(std::size_t requested_budget)
      : budget(std::max<std::size_t>(requested_budget, 1U)) {}

  bool draw(SkCanvas& target,
            const std::shared_ptr<const core::CanonicalPath>& source,
            const RasterKey& key, const SkMatrix& device_matrix,
             core::Color color, float alpha, SceneDrawMetrics& metrics,
              const SkPaint* stroke = nullptr,
              core::StrokeAlignment alignment = core::StrokeAlignment::center,
              std::span<const SkPoint> translations = {},
              std::span<const core::DrawItem> members = {}) {
    detail::ReusableSurfacePool::Lease reusable;
    auto found = entries.find(key);
    if (found != entries.end() && (found->second.owner.lock() != source ||
        found->second.members.size() != members.size() ||
        !std::ranges::equal(found->second.members, members, [](const auto& cached, const auto& item) {
          return cached.lock() == item.path;
        }))) {
      bytes -= found->second.bytes;
      found->second.image.reset();
      if (!members.empty()) reusable = std::move(found->second.backing);
      else surface_pool.recycle(std::move(found->second.backing), metrics);
      entries.erase(found);
      found = entries.end();
    }
    if (found == entries.end()) {
      // An animated shared source replaces its path. Release expired snapshots
      // before acquiring a backing, keeping warmed edits allocation-free.
      for (auto expired = entries.begin(); expired != entries.end();) {
        auto& entry = expired->second;
        // Batch keys survive geometry generations. Keep their bounded backing
        // until redraw/LRU eviction, including across Final/Interactive changes.
        if (!entry.members.empty() || !entry.owner.expired()) { ++expired; continue; }
        bytes -= entry.bytes;
        entry.image.reset();
        surface_pool.recycle(std::move(entry.backing), metrics);
        ++metrics.text_raster_cache_evictions;
        expired = entries.erase(expired);
      }
      const double a = device_matrix.getScaleX();
      const double c = device_matrix.getSkewX();
      const double b = device_matrix.getSkewY();
      const double d = device_matrix.getScaleY();
      auto bounds = source->bounds;
      for (const auto& member : members) bounds = core::united(bounds, member.path->bounds);
      if (stroke) {
        SkRect expanded;
        stroke->computeFastBounds(SkRect::MakeXYWH(bounds.x, bounds.y, bounds.width, bounds.height),
                                  &expanded);
        bounds = {expanded.x(), expanded.y(), expanded.width(), expanded.height()};
      }
      const std::array<core::Point, 4> corners{{
          {bounds.x, bounds.y}, {bounds.x + bounds.width, bounds.y},
          {bounds.x, bounds.y + bounds.height},
          {bounds.x + bounds.width, bounds.y + bounds.height}}};
      double minimum_x = std::numeric_limits<double>::max();
      double minimum_y = std::numeric_limits<double>::max();
      double maximum_x = std::numeric_limits<double>::lowest();
      double maximum_y = std::numeric_limits<double>::lowest();
      for (const auto& corner : corners) {
        const double x = a * corner.x + c * corner.y;
        const double y = b * corner.x + d * corner.y;
        minimum_x = std::min(minimum_x, x);
        minimum_y = std::min(minimum_y, y);
        maximum_x = std::max(maximum_x, x);
        maximum_y = std::max(maximum_y, y);
      }
      constexpr int kGutter = 2;
      if (stroke || !members.empty()) {
        // Match the first frame's device-pixel grid. Subsequent translations reuse
        // the same image, with the existing subpixel reconstruction when needed.
        minimum_x = std::floor(minimum_x + device_matrix.getTranslateX()) - device_matrix.getTranslateX();
        minimum_y = std::floor(minimum_y + device_matrix.getTranslateY()) - device_matrix.getTranslateY();
      }
      if (!std::isfinite(maximum_x - minimum_x) || !std::isfinite(maximum_y - minimum_y) ||
          maximum_x - minimum_x > 2048 - 2 * kGutter ||
          maximum_y - minimum_y > 2048 - 2 * kGutter) return false;
      const auto width = static_cast<int>(std::ceil(maximum_x - minimum_x)) +
          2 * kGutter;
      const auto height = static_cast<int>(std::ceil(maximum_y - minimum_y)) +
          2 * kGutter;
      if (width <= 0 || height <= 0 || width > 2048 || height > 2048) return false;
      // An edited batch retains its largest backing. Its bounds can shrink and
      // grow during a scrub without reallocating an already warmed surface.
      const auto capacity_width = std::max(width, reusable.width);
      const auto capacity_height = std::max(height, reusable.height);
      const bool pooled = capacity_width <= 1024 && capacity_height <= 1024;
      const auto resource_bytes = (pooled ? detail::ReusableSurfacePool::capacity_bytes(capacity_width, capacity_height) :
          static_cast<std::size_t>(capacity_width) * static_cast<std::size_t>(capacity_height) * 8U) +
          members.size() * sizeof(std::weak_ptr<const core::CanonicalPath>);
      if (resource_bytes > budget) return false;
      detail::ReusableSurfacePool::Lease backing;
      if (reusable.surface && reusable.width >= width && reusable.height >= height) {
        backing = std::move(reusable); backing.reused = true;
        ++metrics.retained_surface_pool_reuses;
      } else {
        surface_pool.recycle(std::move(reusable), metrics);
        backing = pooled ? surface_pool.acquire(target, capacity_width, capacity_height, metrics) :
            detail::ReusableSurfacePool::Lease{target.makeSurface(working_info(capacity_width, capacity_height)), capacity_width, capacity_height};
      }
      auto surface = backing.surface;
      if (!surface) return false;
      if (!backing.reused) ++metrics.effect_surface_allocations;
      auto* raster = surface->getCanvas();
      SkAutoCanvasRestore restore(raster, true);
      raster->resetMatrix();
      raster->clear(SK_ColorTRANSPARENT);
      SkMatrix matrix;
      matrix.setAll(static_cast<SkScalar>(a), static_cast<SkScalar>(c),
                    static_cast<SkScalar>(kGutter - minimum_x),
                    static_cast<SkScalar>(b), static_cast<SkScalar>(d),
                    static_cast<SkScalar>(kGutter - minimum_y), 0.0F, 0.0F, 1.0F);
      raster->concat(matrix);
      SkPaint paint;
      if (stroke) paint = *stroke;
      else {
        paint.setAntiAlias(artwork_antialias());
        set_working_color(paint, color);
        paint.setAlphaf(paint.getAlphaf() * alpha);
      }
      if (members.empty()) {
        const auto& path = detail::cached_sk_path(source, metrics);
        if (stroke && alignment != core::StrokeAlignment::center)
          raster->clipPath(path, alignment == core::StrokeAlignment::inside
              ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
        raster->drawPath(path, paint);
      } else {
        // Keep individual painter-order draws: overlapping translucent contours
        // cannot be replaced by one compound fill.
        detail::visit_cached_sk_paths(members, metrics,
            [&](const SkPath& path) { raster->drawPath(path, paint); });
      }
      auto image = surface->makeImageSnapshot();
      if (!image) return false;
      RasterEntry entry{source, std::move(image), minimum_x - kGutter,
                        minimum_y - kGutter, resource_bytes, ++sequence, std::move(backing)};
      entry.members.reserve(members.size());
      for (const auto& member : members) entry.members.emplace_back(member.path);
      bytes += resource_bytes;
      found = entries.emplace(key, std::move(entry)).first;
      if (stroke) ++metrics.stroke_raster_cache_misses;
      else ++metrics.text_raster_cache_misses;
      enforce(metrics);
      found = entries.find(key);
      if (found == entries.end()) return false;
    } else {
      found->second.sequence = ++sequence;
      if (stroke) ++metrics.stroke_raster_cache_hits;
      else ++metrics.text_raster_cache_hits;
    }

    target.save();
    target.resetMatrix();
    const auto& entry = found->second;
    if (translations.empty()) {
      target.drawImage(entry.image,
          static_cast<SkScalar>(device_matrix.getTranslateX() + entry.origin_x),
          static_cast<SkScalar>(device_matrix.getTranslateY() + entry.origin_y),
          SkSamplingOptions(SkFilterMode::kLinear), nullptr);
    } else {
      batch_transforms.clear();
      for (const auto p : translations)
        batch_transforms.push_back(SkRSXform::Make(1, 0,
            static_cast<SkScalar>(p.x() + entry.origin_x),
            static_cast<SkScalar>(p.y() + entry.origin_y)));
      batch_textures.assign(translations.size(),
          SkRect::MakeWH(entry.image->width(), entry.image->height()));
      target.drawAtlas(entry.image.get(),
          SkSpan<const SkRSXform>{batch_transforms.data(), batch_transforms.size()},
          SkSpan<const SkRect>{batch_textures.data(), batch_textures.size()}, {},
          SkBlendMode::kSrcOver, SkSamplingOptions(SkFilterMode::kLinear), nullptr, nullptr);
      metrics.text_raster_cache_hits += translations.size() - 1;
    }
    target.restore();
    metrics.text_raster_cache_bytes = bytes;
    return true;
  }

  void enforce(SceneDrawMetrics& metrics) {
    while (bytes > budget && !entries.empty()) {
      const auto victim = std::ranges::min_element(entries, {}, [](const auto& item) {
        return std::tuple{item.second.sequence,
            reinterpret_cast<std::uintptr_t>(item.first.path),
            RasterKeyHash{}(item.first)};
      });
      bytes -= victim->second.bytes;
      victim->second.image.reset();
      surface_pool.recycle(std::move(victim->second.backing), metrics);
      entries.erase(victim);
      ++metrics.text_raster_cache_evictions;
    }
  }

  std::unordered_map<RasterKey, RasterEntry, RasterKeyHash> entries;
  std::vector<SkPoint> batch_translations;
  std::vector<SkRSXform> batch_transforms;
  std::vector<SkRect> batch_textures;
  std::size_t budget{};
  std::size_t bytes{};
  std::uint64_t sequence{};
  detail::ReusableSurfacePool surface_pool{256U * 1024U};
  detail::ParticleStampCache particle_stamps;
};

TextRasterCache::TextRasterCache(std::size_t byte_budget)
    : impl_(std::make_unique<Impl>(byte_budget)) {}
TextRasterCache::~TextRasterCache() = default;
void TextRasterCache::clear() noexcept {
  impl_->entries.clear();
  impl_->surface_pool.clear();
  impl_->particle_stamps.clear();
  impl_->bytes = 0;
}
bool TextRasterCache::draw_particle_batch(SkCanvas& target, const core::DrawItem& batch,
    core::AffineTransform board_inverse,
    const std::function<void(SkCanvas&, const core::DrawItem&)>& draw_member, SceneDrawMetrics& metrics) {
  return impl_->particle_stamps.draw(target, batch, board_inverse, draw_member, metrics);
}
std::size_t TextRasterCache::bytes() const noexcept { return impl_->bytes; }
std::size_t TextRasterCache::entries() const noexcept { return impl_->entries.size(); }

bool TextRasterCache::draw_solid_fill(
    SkCanvas& target, const std::shared_ptr<const core::CanonicalPath>& source,
    core::Color color, float alpha, double device_scale,
    SceneDrawMetrics& metrics) {
  const auto matrix = target.getLocalToDeviceAs3x3();
  if (!source || matrix.hasPerspective()) return false;
  const auto key = solid_key(source.get(), matrix, color, alpha, device_scale);
  return impl_->draw(target, source, key, matrix, color, alpha, metrics);
}

std::size_t TextRasterCache::draw_solid_batch(SkCanvas& target,
    std::span<const core::DrawItem> items, core::AffineTransform board_inverse,
    double device_scale, SceneDrawMetrics& metrics, bool clip_culling) {
  const auto eligible = [](const core::DrawItem& item) {
    if (!item.path || !item.appearance_resolved || item.appearance_program.size() != 1 ||
        !item.style_program.empty() || !item.appearance_layers.empty() ||
        item.text_layout || item.text_paint_plan || !item.image_key.empty() || item.image_pixels ||
        item.local_clip || item.local_clip_path || item.particle_paint ||
        (item.source.text().empty() && item.world_matrix == core::AffineTransform{} &&
         item.transform != core::TransformIntent{}) ||
        (item.generated_instance && (item.instance_show_index ||
         item.instance_viewport_display == core::ClonerViewportDisplay::bounds ||
         item.instance_viewport_display == core::ClonerViewportDisplay::points))) return false;
    const auto& entry = item.appearance_program.front();
    return entry.kind == core::AppearanceEntryKind::fill && !entry.tag &&
        entry.material.type == core::FillMaterialType::solid &&
        entry.blend_mode == core::BlendMode::normal && !entry.blend_paint &&
        !entry.path_length_material && entry.sdf_sources.empty();
  };
  if (items.size() < 2 || !eligible(items.front()) ||
      core::path_has_only_points(*items.front().path)) return 0;
  const auto view = target.getLocalToDeviceAs3x3();
  if (view.hasPerspective()) return 0;
  const auto& first = items.front();
  // Deformed populations have distinct paths in a common frame. Retain that
  // simple solid-fill run using the same bounded raster cache as shared paths.
  if (items.size() >= 32 && items[1].path != first.path && first.paint_visible && !first.continuous_blend_owner) {
    std::size_t count = 1, elements = first.path->elements.size();
    while (count < std::min<std::size_t>(items.size(), 4096)) {
      const auto& item = items[count];
      if (!eligible(item) || !item.paint_visible || item.owner != first.owner ||
          item.artboard_owner != first.artboard_owner || item.stale != first.stale ||
          item.world_matrix != first.world_matrix || item.continuous_blend_owner ||
          item.composite_scopes != first.composite_scopes ||
          item.appearance_program != first.appearance_program) break;
      elements += item.path->elements.size(); ++count;
    }
    if (count >= 32 && elements >= 4096) {
      const auto m = core::compose(board_inverse, first.world_matrix);
      const auto matrix = SkMatrix::Concat(view, detail::sk_matrix(m));
      const auto& entry = first.appearance_program.front();
      const auto alpha = static_cast<float>((first.stale ? .55 : 1.) * entry.opacity);
      auto key = solid_key(nullptr, matrix, entry.color, alpha, device_scale);
      key.batch_owner = first.owner.text();
      if (impl_->draw(target, first.path, key, matrix, entry.color, alpha, metrics,
              nullptr, core::StrokeAlignment::center, {}, items.first(count))) {
        metrics.items_visited += count; ++metrics.draw_calls; return count;
      }
    }
  }
  SkMatrix first_matrix;
  std::size_t consumed{};
  auto& translations = impl_->batch_translations;
  translations.clear();
  // Only translations may vary: the raster already contains the common linear
  // transform. The bounded run retains painter order, clips and alpha overlap.
  for (const auto& item : items.first(std::min<std::size_t>(items.size(), 4096))) {
    if (!eligible(item) || item.path != first.path || item.owner != first.owner ||
        item.artboard_owner != first.artboard_owner || item.stale != first.stale ||
        item.continuous_blend_owner != first.continuous_blend_owner ||
        item.composite_scopes != first.composite_scopes ||
        item.appearance_program != first.appearance_program) break;
    const auto m = core::compose(board_inverse, item.world_matrix);
    const auto matrix = SkMatrix::Concat(view, detail::sk_matrix(m));
    if (consumed == 0) first_matrix = matrix;
    else if (matrix.getScaleX() != first_matrix.getScaleX() ||
             matrix.getSkewX() != first_matrix.getSkewX() ||
             matrix.getSkewY() != first_matrix.getSkewY() ||
             matrix.getScaleY() != first_matrix.getScaleY()) break;
    ++consumed;
    if (clip_culling && !item.visual_bounds.empty()) {
      const auto bounds = core::transformed_bounds(item.visual_bounds, board_inverse);
      if (target.quickReject(SkRect::MakeXYWH(static_cast<float>(bounds.x),
              static_cast<float>(bounds.y), static_cast<float>(bounds.width),
              static_cast<float>(bounds.height)))) continue;
    }
    translations.push_back({matrix.getTranslateX(), matrix.getTranslateY()});
  }
  if (consumed < 2) return 0;
  if (translations.empty()) return consumed;
  const auto& entry = first.appearance_program.front();
  const auto alpha = static_cast<float>((first.stale ? .55 : 1.) * entry.opacity);
  const auto key = solid_key(first.path.get(), first_matrix, entry.color, alpha, device_scale);
  if (!impl_->draw(target, first.path, key, first_matrix, entry.color, alpha, metrics,
          nullptr, core::StrokeAlignment::center, translations)) return 0;
  metrics.items_visited += translations.size();
  ++metrics.draw_calls;
  return consumed;
}

bool TextRasterCache::draw_stroke(
    SkCanvas& target, const std::shared_ptr<const core::CanonicalPath>& source,
    const SkPaint& paint, core::Color color, core::StrokeAlignment alignment, double device_scale,
    SceneDrawMetrics& metrics) {
  if (!source || source->elements.size() < 2048 || paint.getStyle() != SkPaint::kStroke_Style ||
      paint.getStrokeWidth() <= 0 || !paint.canComputeFastBounds() ||
      paint.getPathEffect() || paint.getColorFilter() || paint.getImageFilter() || paint.getMaskFilter() ||
      paint.asBlendMode() != SkBlendMode::kSrcOver) return false;
  const auto matrix = target.getLocalToDeviceAs3x3();
  if (matrix.hasPerspective()) return false;
  // Solid working-space colors use a uniform shader to preserve fractional RGB.
  // The caller supplies its authored color, rather than keying the shader pointer.
  const float alpha = paint.getAlphaf();
  std::uint32_t alpha_bits{};
  std::memcpy(&alpha_bits, &alpha, sizeof(alpha_bits));
  const RasterKey key{source.get(),
      {scalar_bits(matrix.getScaleX()), scalar_bits(matrix.getSkewX()),
       scalar_bits(matrix.getSkewY()), scalar_bits(matrix.getScaleY())},
      scalar_bits(device_scale),
      {scalar_bits(color.red), scalar_bits(color.green), scalar_bits(color.blue), scalar_bits(color.alpha),
        static_cast<std::uint64_t>(color.space), scalar_bits(color.black),
        core::color_context_identity(color)},
      alpha_bits, {1U + static_cast<std::uint64_t>(alignment), scalar_bits(paint.getStrokeWidth()),
          scalar_bits(paint.getStrokeMiter()), static_cast<std::uint64_t>(paint.getStrokeCap()),
          static_cast<std::uint64_t>(paint.getStrokeJoin())}};
  return impl_->draw(target, source, key, matrix, {}, 1.0F, metrics, &paint, alignment);
}

}  // namespace vecto::renderer
