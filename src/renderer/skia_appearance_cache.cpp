#include "skia_working_color.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_blend_mode.hpp"
#include "skia_surface_pool.hpp"
#include "skia_adapter_conversions.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer {
namespace {

constexpr std::size_t kHardBudget = 16U * 1024U * 1024U;
constexpr std::size_t kMaximumEntryBytes = 4U * 1024U * 1024U;
constexpr int kMaximumTileDimension = 1024;
constexpr std::size_t kLayersPerChunk = 8;
constexpr std::uint32_t kAnimatedMissLimit = 8;
constexpr std::size_t kMaximumProtectedHitKeys = 4;
constexpr std::size_t kMaximumAdmissions = 4096;
constexpr int kGutter = 2;

std::uint64_t scalar_bits(double value) noexcept {
  std::uint64_t result{};
  static_assert(sizeof(result) == sizeof(value));
  std::memcpy(&result, &value, sizeof(result));
  return result;
}

void append_color(std::vector<std::uint64_t>& tokens, core::Color color) {
  for (double channel : {color.red, color.green, color.blue, color.alpha, color.black})
    tokens.push_back(scalar_bits(channel));
  tokens.push_back(static_cast<std::uint64_t>(color.space));
  tokens.push_back(core::color_context_identity(color));
}

struct AppearanceKey final {
  std::vector<std::uint64_t> tokens;
  friend bool operator==(const AppearanceKey&, const AppearanceKey&) = default;
};

struct AppearanceKeyHash final {
  std::size_t operator()(const AppearanceKey& key) const noexcept {
    std::size_t value = 1469598103934665603ULL;
    for (const auto token : key.tokens) {
      value ^= std::hash<std::uint64_t>{}(token) + 0x9e3779b97f4a7c15ULL +
          (value << 6U) + (value >> 2U);
    }
    return value;
  }
};

struct CompositeKey final {
  AppearanceKey appearance;
  std::uint64_t result_identity{};
  std::uint64_t fill_rule{};
  std::array<std::uint64_t, 6> transform{};
  friend bool operator==(const CompositeKey&, const CompositeKey&) = default;
};

struct CompositeKeyHash final {
  std::size_t operator()(const CompositeKey& key) const noexcept {
    std::size_t value = AppearanceKeyHash{}(key.appearance);
    const auto append = [&value](std::uint64_t token) {
      value ^= std::hash<std::uint64_t>{}(token) + 0x9e3779b97f4a7c15ULL +
          (value << 6U) + (value >> 2U);
    };
    append(key.result_identity);
    append(key.fill_rule);
    for (const auto token : key.transform) append(token);
    return value;
  }
};

struct EffectiveTransform final {
  double a{};
  double b{};
  double c{};
  double d{};
  double fraction_x{};
  double fraction_y{};
  double integral_x{};
  double integral_y{};
};

EffectiveTransform effective_transform(
    const SkMatrix& parent, core::AffineTransform replay) noexcept {
  const double tx = parent.getScaleX() * replay.tx +
      parent.getSkewX() * replay.ty + parent.getTranslateX();
  const double ty = parent.getSkewY() * replay.tx +
      parent.getScaleY() * replay.ty + parent.getTranslateY();
  const double integral_x = std::floor(tx);
  const double integral_y = std::floor(ty);
  return {
      parent.getScaleX() * replay.a + parent.getSkewX() * replay.b,
      parent.getSkewY() * replay.a + parent.getScaleY() * replay.b,
      parent.getScaleX() * replay.c + parent.getSkewX() * replay.d,
      parent.getSkewY() * replay.c + parent.getScaleY() * replay.d,
      tx - integral_x, ty - integral_y, integral_x, integral_y};
}

struct Tile final {
  const core::EvaluatedAppearanceLayer* layer{};
  EffectiveTransform transform;
  int origin_x{};
  int origin_y{};
  int width{};
  int height{};
};

bool prepare_tile(const core::EvaluatedAppearanceLayer& layer,
                  const SkMatrix& parent, Tile& tile) {
  if (!layer.path || layer.path->bounds.empty()) return false;
  tile.layer = &layer;
  tile.transform = effective_transform(parent, layer.replay_transform);
  const auto bounds = layer.path->bounds;
  const std::array<core::Point, 4> corners{{
      {bounds.x, bounds.y}, {bounds.x + bounds.width, bounds.y},
      {bounds.x, bounds.y + bounds.height},
      {bounds.x + bounds.width, bounds.y + bounds.height}}};
  double minimum_x = std::numeric_limits<double>::max();
  double minimum_y = std::numeric_limits<double>::max();
  double maximum_x = std::numeric_limits<double>::lowest();
  double maximum_y = std::numeric_limits<double>::lowest();
  for (const auto& corner : corners) {
    const double x = tile.transform.a * corner.x +
        tile.transform.c * corner.y + tile.transform.fraction_x;
    const double y = tile.transform.b * corner.x +
        tile.transform.d * corner.y + tile.transform.fraction_y;
    minimum_x = std::min(minimum_x, x);
    minimum_y = std::min(minimum_y, y);
    maximum_x = std::max(maximum_x, x);
    maximum_y = std::max(maximum_y, y);
  }
  tile.origin_x = static_cast<int>(std::floor(minimum_x)) - kGutter;
  tile.origin_y = static_cast<int>(std::floor(minimum_y)) - kGutter;
  tile.width = static_cast<int>(std::ceil(maximum_x)) - tile.origin_x + kGutter;
  tile.height = static_cast<int>(std::ceil(maximum_y)) - tile.origin_y + kGutter;
  return tile.width > 0 && tile.height > 0 &&
      tile.width <= kMaximumTileDimension && tile.height <= kMaximumTileDimension;
}

AppearanceKey make_key(const std::vector<Tile>& tiles,
                       core::EvaluationQuality quality, double device_scale,
                       bool stale) {
  AppearanceKey key;
  key.tokens.reserve(6U + tiles.size() * 12U);
  key.tokens.push_back(4U);  // Packed source-local atlas contract version.
  key.tokens.push_back(tiles.size());
  key.tokens.push_back(static_cast<std::uint64_t>(quality));
  key.tokens.push_back(scalar_bits(device_scale));
  key.tokens.push_back(stale ? 1U : 0U);
  key.tokens.push_back(static_cast<std::uint64_t>(core::active_blend_mode_space()));
  const double anchor_x = tiles.front().transform.integral_x;
  const double anchor_y = tiles.front().transform.integral_y;
  for (const auto& tile : tiles) {
    const auto& layer = *tile.layer;
    key.tokens.push_back(layer.geometry_fingerprint
        ? layer.geometry_fingerprint : core::path_fingerprint(*layer.path).low);
    key.tokens.push_back(static_cast<std::uint64_t>(layer.path->fill_rule));
    append_color(key.tokens, layer.color);
    key.tokens.push_back(scalar_bits(tile.transform.a));
    key.tokens.push_back(scalar_bits(tile.transform.b));
    key.tokens.push_back(scalar_bits(tile.transform.c));
    key.tokens.push_back(scalar_bits(tile.transform.d));
    key.tokens.push_back(scalar_bits(tile.transform.fraction_x));
    key.tokens.push_back(scalar_bits(tile.transform.fraction_y));
    key.tokens.push_back(scalar_bits(tile.transform.integral_x - anchor_x));
    key.tokens.push_back(scalar_bits(tile.transform.integral_y - anchor_y));
    key.tokens.push_back(static_cast<std::uint64_t>(tile.width));
    key.tokens.push_back(static_cast<std::uint64_t>(tile.height));
  }
  return key;
}

CompositeKey make_composite_key(
    const AppearanceKey& appearance,
    const std::shared_ptr<const core::CanonicalPath>& result,
    const SkMatrix& parent) {
  CompositeKey key;
  key.appearance = appearance;
  key.result_identity = static_cast<std::uint64_t>(
      reinterpret_cast<std::uintptr_t>(result.get()));
  key.fill_rule = static_cast<std::uint64_t>(result->fill_rule);
  const auto transform = effective_transform(parent, {});
  key.transform = {scalar_bits(transform.a), scalar_bits(transform.b),
                   scalar_bits(transform.c), scalar_bits(transform.d),
                   scalar_bits(transform.fraction_x),
                   scalar_bits(transform.fraction_y)};
  return key;
}

struct OutputTile final {
  sk_sp<SkImage> image;
  detail::ReusableSurfacePool::Lease backing;
  int origin_x{};
  int origin_y{};
  int width{};
  int height{};
};

struct AppearanceEntry final {
  std::vector<std::weak_ptr<const core::CanonicalPath>> owners;
  std::vector<OutputTile> tiles;
  std::string admission_owner;
  std::size_t admission_key{};
  std::size_t bytes{};
  std::uint64_t sequence{};
};

struct CompositeEntry final {
  std::weak_ptr<const core::CanonicalPath> result_owner;
  std::vector<std::weak_ptr<const core::CanonicalPath>> appearance_owners;
  std::vector<OutputTile> tiles;
  std::string clip_admission_owner;
  std::size_t clip_admission_key{};
  std::size_t bytes{};
  std::uint64_t sequence{};
};

struct Admission final {
  bool has_first_key{};
  std::size_t first_key{};
  std::vector<std::size_t> protected_hit_keys;
  std::size_t last_key{};
  std::uint32_t consecutive_misses{};
  std::uint64_t sequence{};

  [[nodiscard]] bool protects(std::size_t key) const noexcept {
    return (has_first_key && first_key == key) ||
        std::ranges::find(protected_hit_keys, key) != protected_hit_keys.end();
  }
};

using AppearanceEntries =
    std::unordered_map<AppearanceKey, AppearanceEntry, AppearanceKeyHash>;
using CompositeEntries =
    std::unordered_map<CompositeKey, CompositeEntry, CompositeKeyHash>;

bool entry_matches(const AppearanceEntry& entry, const std::vector<Tile>& tiles) {
  if (entry.owners.size() != tiles.size()) return false;
  for (std::size_t index = 0; index < tiles.size(); ++index) {
    if (entry.owners[index].lock() != tiles[index].layer->path) return false;
  }
  return true;
}

bool entry_matches(const CompositeEntry& entry,
                   const std::shared_ptr<const core::CanonicalPath>& result,
                   const std::vector<Tile>& tiles) {
  if (entry.result_owner.lock() != result ||
      entry.appearance_owners.size() != tiles.size()) return false;
  for (std::size_t index = 0; index < tiles.size(); ++index) {
    if (entry.appearance_owners[index].lock() != tiles[index].layer->path) return false;
  }
  return true;
}

void draw_direct_chunk(SkCanvas& target, const std::vector<Tile>& tiles,
                       bool stale, SceneDrawMetrics& metrics) {
  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  for (const auto& tile : tiles) {
    const auto& layer = *tile.layer;
    target.save();
    const SkMatrix replay = detail::sk_matrix(layer.replay_transform);
    target.concat(replay);
    set_working_color(paint, layer.color);
    paint.setAlphaf(static_cast<float>(layer.opacity * (stale ? 0.55 : 1.0)));
    detail::apply_blend_mode(paint, layer.blend_mode);
    target.drawPath(detail::cached_sk_path(layer.path, metrics), paint);
    target.restore();
  }
}

}  // namespace

struct RetainedAppearanceCache::Impl final {
  explicit Impl(std::size_t requested_budget)
      : budget(std::clamp<std::size_t>(requested_budget, 1U, kHardBudget)),
        surface_pool(budget) {}

  bool admit(const std::string& owner, std::size_t key_hash,
             std::size_t maximum_protected_keys, SceneDrawMetrics& metrics) {
    auto& state = admissions[owner];
    if (!state.has_first_key) {
      state.has_first_key = true;
      state.first_key = key_hash;
    } else if (!state.protects(key_hash) &&
               1U + state.protected_hit_keys.size() < maximum_protected_keys &&
               state.protected_hit_keys.size() < kMaximumProtectedHitKeys) {
      state.protected_hit_keys.push_back(key_hash);
    }
    state.sequence = ++sequence;
    if (state.last_key != key_hash) {
      state.last_key = key_hash;
      ++state.consecutive_misses;
      if (state.consecutive_misses > 1U) {
        for (auto entry = entries.begin(); entry != entries.end();) {
          const bool expired = std::ranges::any_of(
              entry->second.owners, [](const auto& candidate) {
                return candidate.expired();
              });
          if (entry->second.admission_owner == owner &&
              (expired || !state.protects(entry->second.admission_key))) {
            bytes -= entry->second.bytes;
            recycle(entry->second.tiles, metrics);
            entry = entries.erase(entry);
            ++metrics.retained_clip_animation_evictions;
          } else {
            ++entry;
          }
        }
        for (auto entry = composites.begin(); entry != composites.end();) {
          if (entry->second.clip_admission_owner == owner &&
              (entry->second.result_owner.expired() ||
               !state.protects(entry->second.clip_admission_key))) {
            bytes -= entry->second.bytes;
            recycle(entry->second.tiles, metrics);
            entry = composites.erase(entry);
            ++metrics.retained_clip_animation_evictions;
          } else {
            ++entry;
          }
        }
      }
    }
    while (admissions.size() > kMaximumAdmissions) {
      const auto victim = std::ranges::min_element(
          admissions, {}, [](const auto& candidate) {
            return std::tuple{candidate.second.sequence, candidate.first};
          });
      if (victim == admissions.end()) break;
      admissions.erase(victim);
    }
    if (state.consecutive_misses <= kAnimatedMissLimit) return true;
    ++metrics.retained_appearance_cache_bypasses;
    return false;
  }

  void record_hit(const std::string& owner, std::size_t key_hash) {
    auto& state = admissions[owner];
    if (!state.has_first_key) {
      state.has_first_key = true;
      state.first_key = key_hash;
    }
    state.last_key = key_hash;
    state.consecutive_misses = 0;
    state.sequence = ++sequence;
  }

  void release_transient_capacity(SceneDrawMetrics& metrics) {
    if (!transient_capacity_live) return;
    detail::return_recycled_transient_sk_path(transient_result_path, metrics);
    transient_capacity_live = false;
    ++metrics.retained_clip_transient_releases;
  }

  void recycle(std::vector<OutputTile>& tiles, SceneDrawMetrics& metrics) {
    for (auto& tile : tiles) {
      tile.image.reset();
      surface_pool.recycle(std::move(tile.backing), metrics);
    }
    tiles.clear();
  }

  void erase(AppearanceEntries::iterator entry, SceneDrawMetrics& metrics) {
    bytes -= entry->second.bytes;
    recycle(entry->second.tiles, metrics);
    entries.erase(entry);
  }

  void erase(CompositeEntries::iterator entry, SceneDrawMetrics& metrics) {
    bytes -= entry->second.bytes;
    recycle(entry->second.tiles, metrics);
    composites.erase(entry);
  }

  bool evict_until(std::size_t required, SceneDrawMetrics& metrics,
                   const AppearanceEntry* protected_appearance = nullptr) {
    while (bytes + required > budget && (!entries.empty() || !composites.empty())) {
      auto appearance = entries.end();
      for (auto candidate = entries.begin(); candidate != entries.end(); ++candidate) {
        if (&candidate->second == protected_appearance) continue;
        if (appearance == entries.end() ||
            candidate->second.sequence < appearance->second.sequence) {
          appearance = candidate;
        }
      }
      const auto composite = std::ranges::min_element(
          composites, {}, [](const auto& candidate) { return candidate.second.sequence; });
      if (appearance == entries.end() && composite == composites.end()) return false;
      const bool evict_appearance = composite == composites.end() ||
          (appearance != entries.end() &&
           appearance->second.sequence < composite->second.sequence);
      if (evict_appearance) {
        bytes -= appearance->second.bytes;
        recycle(appearance->second.tiles, metrics);
        entries.erase(appearance);
      } else {
        bytes -= composite->second.bytes;
        recycle(composite->second.tiles, metrics);
        composites.erase(composite);
      }
      ++metrics.retained_appearance_cache_evictions;
    }
    return bytes + required <= budget;
  }

  AppearanceEntries::iterator build(
      SkCanvas& target, AppearanceKey key, std::vector<Tile> tiles,
      bool stale, const std::string& admission_owner,
      std::size_t admission_key, SceneDrawMetrics& metrics) {
    const double anchor_x = tiles.front().transform.integral_x;
    const double anchor_y = tiles.front().transform.integral_y;
    struct Cluster final {
      std::size_t first{};
      std::size_t last{};
      double minimum_x{};
      double minimum_y{};
      double maximum_x{};
      double maximum_y{};
      std::size_t occupied_area{};
    };
    std::vector<Cluster> clusters;
    for (std::size_t index = 0; index < tiles.size(); ++index) {
      const auto& tile = tiles[index];
      const double x = tile.transform.integral_x - anchor_x + tile.origin_x;
      const double y = tile.transform.integral_y - anchor_y + tile.origin_y;
      const double right = x + tile.width;
      const double bottom = y + tile.height;
      const std::size_t area = static_cast<std::size_t>(tile.width) * tile.height;
      if (clusters.empty()) {
        clusters.push_back({index, index + 1, x, y, right, bottom, area});
        continue;
      }
      auto& cluster = clusters.back();
      const double combined_minimum_x = std::min(cluster.minimum_x, x);
      const double combined_minimum_y = std::min(cluster.minimum_y, y);
      const double combined_maximum_x = std::max(cluster.maximum_x, right);
      const double combined_maximum_y = std::max(cluster.maximum_y, bottom);
      const auto combined_width = static_cast<std::size_t>(
          combined_maximum_x - combined_minimum_x);
      const auto combined_height = static_cast<std::size_t>(
          combined_maximum_y - combined_minimum_y);
      const auto combined_area = combined_width * combined_height;
      const auto occupied_area = cluster.occupied_area + area;
      if (combined_width <= kMaximumTileDimension &&
          combined_height <= kMaximumTileDimension &&
          combined_area <= std::max<std::size_t>(occupied_area * 4U, 4096U)) {
        cluster.last = index + 1;
        cluster.minimum_x = combined_minimum_x;
        cluster.minimum_y = combined_minimum_y;
        cluster.maximum_x = combined_maximum_x;
        cluster.maximum_y = combined_maximum_y;
        cluster.occupied_area = occupied_area;
      } else {
        clusters.push_back({index, index + 1, x, y, right, bottom, area});
      }
    }
    if (clusters.size() > 32U) return entries.end();
    std::size_t pixel_bytes{};
    for (const auto& cluster : clusters) {
      pixel_bytes += detail::ReusableSurfacePool::capacity_bytes(
          static_cast<int>(cluster.maximum_x - cluster.minimum_x),
          static_cast<int>(cluster.maximum_y - cluster.minimum_y));
    }
    const auto retained_bytes = pixel_bytes + sizeof(AppearanceKey) +
        key.tokens.capacity() * sizeof(std::uint64_t) + sizeof(AppearanceEntry) +
        clusters.size() * sizeof(OutputTile) +
        tiles.size() * sizeof(std::weak_ptr<const core::CanonicalPath>) +
        admission_owner.size() + 1U;
    metrics.retained_appearance_largest_entry_bytes = std::max(
        metrics.retained_appearance_largest_entry_bytes, retained_bytes);
    if (retained_bytes > kMaximumEntryBytes || retained_bytes > budget) {
      return entries.end();
    }
    if (!evict_until(retained_bytes, metrics)) return entries.end();
    SkPaint paint;
    paint.setAntiAlias(artwork_antialias());
    AppearanceEntry entry;
    entry.admission_owner = admission_owner;
    entry.admission_key = admission_key;
    entry.owners.reserve(tiles.size());
    entry.tiles.reserve(clusters.size());
    for (const auto& cluster : clusters) {
      const int width = static_cast<int>(cluster.maximum_x - cluster.minimum_x);
      const int height = static_cast<int>(cluster.maximum_y - cluster.minimum_y);
      auto backing = surface_pool.acquire(target, width, height, metrics);
      if (!backing.surface) {
        recycle(entry.tiles, metrics);
        return entries.end();
      }
      if (!backing.reused) ++metrics.retained_appearance_surface_allocations;
      auto* raster = backing.surface->getCanvas();
      raster->clear(SK_ColorTRANSPARENT);
      for (std::size_t index = cluster.first; index < cluster.last; ++index) {
        const auto& tile = tiles[index];
        SkMatrix matrix;
        matrix.setAll(
            static_cast<SkScalar>(tile.transform.a),
            static_cast<SkScalar>(tile.transform.c),
            static_cast<SkScalar>(tile.transform.integral_x - anchor_x -
                                  cluster.minimum_x + tile.transform.fraction_x),
            static_cast<SkScalar>(tile.transform.b),
            static_cast<SkScalar>(tile.transform.d),
            static_cast<SkScalar>(tile.transform.integral_y - anchor_y -
                                  cluster.minimum_y + tile.transform.fraction_y),
            0.0F, 0.0F, 1.0F);
        raster->setMatrix(matrix);
        set_working_color(paint, tile.layer->color);
        paint.setAlphaf(stale ? 0.55F : 1.0F);
        raster->drawPath(detail::cached_sk_path(tile.layer->path, metrics), paint);
      }
      auto image = backing.surface->makeImageSnapshot();
      if (!image) {
        surface_pool.recycle(std::move(backing), metrics);
        recycle(entry.tiles, metrics);
        return entries.end();
      }
      entry.tiles.push_back({std::move(image), std::move(backing),
                             static_cast<int>(cluster.minimum_x),
                             static_cast<int>(cluster.minimum_y), width, height});
    }
    for (const auto& tile : tiles) entry.owners.push_back(tile.layer->path);
    entry.bytes = retained_bytes;
    entry.sequence = ++sequence;
    bytes += retained_bytes;
    return entries.emplace(std::move(key), std::move(entry)).first;
  }

  CompositeEntries::iterator build_composite(
      SkCanvas& target, CompositeKey key, const AppearanceEntry& appearance,
      const std::vector<Tile>& tiles,
      const std::shared_ptr<const core::CanonicalPath>& result,
      const SkMatrix& parent, const std::string& clip_admission_owner,
      std::size_t clip_admission_key, SceneDrawMetrics& metrics) {
    const auto& appearance_tiles = appearance.tiles;
    std::size_t pixel_bytes{};
    for (const auto& tile : appearance_tiles) {
      pixel_bytes += static_cast<std::size_t>(tile.backing.width) *
          static_cast<std::size_t>(tile.backing.height) * 8U;
    }
    const auto retained_bytes = pixel_bytes + sizeof(CompositeKey) +
        key.appearance.tokens.capacity() * sizeof(std::uint64_t) +
        sizeof(CompositeEntry) + appearance_tiles.size() * sizeof(OutputTile) +
        tiles.size() * sizeof(std::weak_ptr<const core::CanonicalPath>) +
        clip_admission_owner.size() + 1U;
    metrics.retained_clip_largest_entry_bytes = std::max(
        metrics.retained_clip_largest_entry_bytes, retained_bytes);
    if (retained_bytes > kMaximumEntryBytes || retained_bytes > budget) {
      return composites.end();
    }
    if (!evict_until(retained_bytes, metrics, &appearance)) return composites.end();
    CompositeEntry entry;
    entry.result_owner = result;
    entry.clip_admission_owner = clip_admission_owner;
    entry.clip_admission_key = clip_admission_key;
    entry.appearance_owners.reserve(tiles.size());
    entry.tiles.reserve(appearance_tiles.size());
    const auto result_transform = effective_transform(parent, {});
    const double appearance_anchor_x = tiles.front().transform.integral_x;
    const double appearance_anchor_y = tiles.front().transform.integral_y;
    const auto& result_path = detail::cached_sk_path(result, metrics);
    for (const auto& tile : appearance_tiles) {
      const int width = tile.width;
      const int height = tile.height;
      if (width <= 0 || height <= 0 || width > kMaximumTileDimension ||
          height > kMaximumTileDimension) return composites.end();
      auto backing = surface_pool.acquire(target, width, height, metrics);
      if (!backing.surface) {
        recycle(entry.tiles, metrics);
        return composites.end();
      }
      if (!backing.reused) ++metrics.retained_clip_surface_allocations;
      auto* raster = backing.surface->getCanvas();
      raster->clear(SK_ColorTRANSPARENT);
      SkMatrix result_matrix;
      result_matrix.setAll(
          static_cast<SkScalar>(result_transform.a),
          static_cast<SkScalar>(result_transform.c),
          static_cast<SkScalar>(result_transform.integral_x - appearance_anchor_x +
                                result_transform.fraction_x - tile.origin_x),
          static_cast<SkScalar>(result_transform.b),
          static_cast<SkScalar>(result_transform.d),
          static_cast<SkScalar>(result_transform.integral_y - appearance_anchor_y +
                                result_transform.fraction_y - tile.origin_y),
          0.0F, 0.0F, 1.0F);
      raster->setMatrix(result_matrix);
      raster->clipPath(result_path, artwork_antialias());
      raster->resetMatrix();
      raster->drawImage(tile.image, 0.0F, 0.0F,
                        SkSamplingOptions(SkFilterMode::kNearest), nullptr);
      auto image = backing.surface->makeImageSnapshot();
      if (!image) {
        surface_pool.recycle(std::move(backing), metrics);
        recycle(entry.tiles, metrics);
        return composites.end();
      }
      entry.tiles.push_back({std::move(image), std::move(backing),
                             tile.origin_x, tile.origin_y, width, height});
    }
    for (const auto& tile : tiles) entry.appearance_owners.push_back(tile.layer->path);
    entry.bytes = retained_bytes;
    entry.sequence = ++sequence;
    bytes += retained_bytes;
    return composites.emplace(std::move(key), std::move(entry)).first;
  }

  void draw_entry(SkCanvas& target, const AppearanceEntry& entry,
                  const std::vector<Tile>& tiles) {
    target.save();
    target.resetMatrix();
    for (const auto& tile : entry.tiles) {
      const float x = static_cast<float>(tiles.front().transform.integral_x +
                                         tile.origin_x);
      const float y = static_cast<float>(tiles.front().transform.integral_y +
                                         tile.origin_y);
      target.drawImage(tile.image, x, y,
                       SkSamplingOptions(SkFilterMode::kNearest), nullptr);
    }
    target.restore();
  }


  void draw_entry(SkCanvas& target, const CompositeEntry& entry,
                  const std::vector<Tile>& tiles) {
    target.save();
    target.resetMatrix();
    for (const auto& tile : entry.tiles) {
      const float x = static_cast<float>(tiles.front().transform.integral_x +
                                         tile.origin_x);
      const float y = static_cast<float>(tiles.front().transform.integral_y +
                                         tile.origin_y);
      target.drawImage(tile.image, x, y,
                       SkSamplingOptions(SkFilterMode::kNearest), nullptr);
    }
    target.restore();
  }

  AppearanceEntries entries;
  CompositeEntries composites;
  std::unordered_map<std::string, Admission> admissions;
  std::size_t budget{};
  std::size_t bytes{};
  std::uint64_t sequence{};
  bool transient_capacity_live{};
  detail::ReusableSkPath transient_result_path;
  detail::ReusableSurfacePool surface_pool;
};

RetainedAppearanceCache::RetainedAppearanceCache(std::size_t byte_budget)
    : impl_(std::make_unique<Impl>(byte_budget)) {}
RetainedAppearanceCache::~RetainedAppearanceCache() = default;
void RetainedAppearanceCache::clear() noexcept {
  impl_->entries.clear();
  impl_->composites.clear();
  impl_->admissions.clear();
  impl_->surface_pool.clear();
  impl_->bytes = 0;
}
std::size_t RetainedAppearanceCache::bytes() const noexcept { return impl_->bytes; }
std::size_t RetainedAppearanceCache::entries() const noexcept {
  return impl_->entries.size() + impl_->composites.size();
}

#include "skia_appearance_draw.inc"

}  // namespace vecto::renderer
