#include "vecto/core/point_cloud.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

std::uint32_t hash32(std::uint32_t value) noexcept {
  value = (value ^ (value >> 16U)) * 0x45d9f3bu;
  value = (value ^ (value >> 16U)) * 0x45d9f3bu;
  return value ^ (value >> 16U);
}

std::uint32_t identity_seed(std::string_view value) noexcept {
  std::uint32_t hash = 0x811c9dc5u;
  for (const unsigned char character : value) {
    hash ^= character;
    hash *= 0x01000193u;
  }
  return hash;
}

double random_unit(std::int32_t seed, std::uint32_t stamp,
                   std::uint32_t candidate = 0,
                   std::uint32_t channel = 0) noexcept {
  return static_cast<double>(hash32(static_cast<std::uint32_t>(seed) ^
      ((stamp + 1U) * 0x9e3779b1u) ^
      ((candidate + 1U) * 0x85ebca6bu) ^
      ((channel + 1U) * 0xc2b2ae35u))) / 4294967296.0;
}

double identity_random(std::int32_t seed, std::string_view id) noexcept {
  return static_cast<double>(hash32(identity_seed(id) ^
      static_cast<std::uint32_t>(seed))) / 4294967296.0;
}

bool bounded(Point point) noexcept {
  return is_finite(point.x) && is_finite(point.y) &&
      std::abs(point.x) <= kMaximumPointCloudCoordinate &&
      std::abs(point.y) <= kMaximumPointCloudCoordinate;
}

struct StrokeSample final { Point point; double rotation{}; };

std::vector<StrokeSample> resample(std::span<const Point> stroke,
                                   double spacing) {
  std::vector<StrokeSample> result;
  if (stroke.empty()) return result;
  if (stroke.size() == 1) return {{stroke.front(), 0.0}};
  const double interval = std::max(1.0e-6, spacing);
  double carried{};
  for (std::size_t index = 1; index < stroke.size() && result.size() < 16384;
       ++index) {
    const Point start = stroke[index - 1], end = stroke[index];
    const double dx = end.x - start.x, dy = end.y - start.y;
    const double length = std::hypot(dx, dy);
    if (length <= 1.0e-9) continue;
    const double rotation = std::atan2(dy, dx) * 180.0 / std::numbers::pi;
    if (result.empty()) result.push_back({start, rotation});
    double distance = interval - carried;
    while (distance <= length + 1.0e-9 && result.size() < 16384) {
      const double ratio = std::min(1.0, distance / length);
      result.push_back({{start.x + dx * ratio, start.y + dy * ratio}, rotation});
      distance += interval;
    }
    carried = std::fmod(carried + length, interval);
  }
  if (result.empty()) result.push_back({stroke.front(), 0.0});
  return result;
}

class DynamicPointIndex final {
 public:
  explicit DynamicPointIndex(double cell_size)
      : cell_size_(std::max(0.5, cell_size)) {}

  [[nodiscard]] bool any_near(Point point, double radius) const {
    const auto min_x = cell(point.x - radius), max_x = cell(point.x + radius);
    const auto min_y = cell(point.y - radius), max_y = cell(point.y + radius);
    const double squared = radius * radius;
    for (std::int64_t y = min_y; y <= max_y; ++y)
      for (std::int64_t x = min_x; x <= max_x; ++x) {
        const auto found = cells_.find(key(x, y));
        if (found == cells_.end()) continue;
        if (std::ranges::any_of(found->second, [&](Point other) {
              const double dx = other.x - point.x, dy = other.y - point.y;
              return dx * dx + dy * dy < squared;
            })) return true;
      }
    return false;
  }

  void add(Point point) {
    cells_[key(cell(point.x), cell(point.y))].push_back(point);
  }

 private:
  [[nodiscard]] std::int64_t cell(double coordinate) const noexcept {
    return static_cast<std::int64_t>(std::floor(coordinate / cell_size_));
  }
  [[nodiscard]] static std::uint64_t key(std::int64_t x,
                                         std::int64_t y) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32U) |
        static_cast<std::uint32_t>(y);
  }
  double cell_size_{};
  std::unordered_map<std::uint64_t, std::vector<Point>> cells_;
};

class SpatialIndex final {
 public:
  SpatialIndex(std::span<const PointCloudPoint> points, double cell_size)
      : cell_size_(std::max(1.0, cell_size)) {
    positions_.reserve(points.size());
    for (std::size_t index = 0; index < points.size(); ++index) {
      positions_.push_back(points[index].position);
      cells_[key(cell(points[index].position.x), cell(points[index].position.y))]
          .push_back(index);
    }
  }

  [[nodiscard]] Point position(std::size_t index) const noexcept {
    return positions_[index];
  }

  [[nodiscard]] std::vector<std::size_t> query(Point center,
                                                double radius) const {
    std::vector<std::size_t> result;
    if (!is_finite(radius) || radius < 0.0) return result;
    const auto min_x = cell(center.x - radius), max_x = cell(center.x + radius);
    const auto min_y = cell(center.y - radius), max_y = cell(center.y + radius);
    const double squared = radius * radius;
    for (std::int64_t y = min_y; y <= max_y; ++y)
      for (std::int64_t x = min_x; x <= max_x; ++x) {
        const auto found = cells_.find(key(x, y));
        if (found == cells_.end()) continue;
        for (const auto index : found->second) {
          const double dx = positions_[index].x - center.x;
          const double dy = positions_[index].y - center.y;
          if (dx * dx + dy * dy <= squared) result.push_back(index);
        }
      }
    return result;
  }

 private:
  [[nodiscard]] std::int64_t cell(double coordinate) const noexcept {
    return static_cast<std::int64_t>(std::floor(coordinate / cell_size_));
  }
  [[nodiscard]] static std::uint64_t key(std::int64_t x,
                                         std::int64_t y) noexcept {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32U) |
        static_cast<std::uint32_t>(y);
  }
  std::vector<Point> positions_;
  double cell_size_{};
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells_;
};

std::unordered_set<std::size_t> affected(const SpatialIndex& index,
                                         std::span<const Point> stroke,
                                         double radius) {
  std::unordered_set<std::size_t> result;
  for (const auto& sample : resample(stroke, std::max(0.5, radius * 0.5)))
    for (const auto point : index.query(sample.point, radius)) result.insert(point);
  return result;
}

double normalize_angle(double value) noexcept {
  value = std::fmod(value + 180.0, 360.0);
  if (value < 0.0) value += 360.0;
  return value - 180.0;
}

}  // namespace

void PointCloudStrokeCache::reset(std::span<const PointCloudPoint> points,
                                  double cell_size) {
  cell_size_ = std::max(0.5, cell_size);
  cells_.clear(); identities_.clear();
  identities_.reserve(points.size());
  for (const auto& point : points) add(point);
}

bool PointCloudStrokeCache::any_near(Point point, double radius) const {
  const auto min_x = cell(point.x - radius), max_x = cell(point.x + radius);
  const auto min_y = cell(point.y - radius), max_y = cell(point.y + radius);
  const double squared = radius * radius;
  for (std::int64_t y = min_y; y <= max_y; ++y)
    for (std::int64_t x = min_x; x <= max_x; ++x) {
      const auto found = cells_.find(key(x, y));
      if (found == cells_.end()) continue;
      if (std::ranges::any_of(found->second, [&](Point other) {
            const double dx = other.x - point.x, dy = other.y - point.y;
            return dx * dx + dy * dy < squared;
          })) return true;
    }
  return false;
}

bool PointCloudStrokeCache::contains_identity(std::string_view id) const {
  return identities_.contains(std::string{id});
}

void PointCloudStrokeCache::add(const PointCloudPoint& point) {
  cells_[key(cell(point.position.x), cell(point.position.y))].push_back(point.position);
  identities_.insert(point.id.text());
}

std::int64_t PointCloudStrokeCache::cell(double coordinate) const noexcept {
  return static_cast<std::int64_t>(std::floor(coordinate / cell_size_));
}

std::uint64_t PointCloudStrokeCache::key(std::int64_t x,
                                         std::int64_t y) noexcept {
  return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32U) |
      static_cast<std::uint32_t>(y);
}

PointCloudBrushMode point_cloud_brush_mode_for_modifiers(
    PointCloudBrushMode mode, bool shift, bool control) noexcept {
  return control ? PointCloudBrushMode::erase
                 : shift ? PointCloudBrushMode::relax : mode;
}

double point_cloud_radius_from_horizontal_drag(
    double start_radius, double screen_delta_x,
    double local_units_per_screen_pixel) noexcept {
  if (!is_finite(start_radius) || !is_finite(screen_delta_x) ||
      !is_finite(local_units_per_screen_pixel) ||
      local_units_per_screen_pixel <= 0.0)
    return start_radius;
  return std::clamp(start_radius + screen_delta_x * local_units_per_screen_pixel,
                    1.0, 1000.0);
}

std::optional<std::vector<PointCloudPoint>> apply_point_cloud_stroke(
    std::span<const PointCloudPoint> existing, std::span<const Point> stroke,
    const PointCloudBrushSettings& settings, std::int32_t seed,
    const PointCloudIdFactory& create_id) {
  return apply_point_cloud_stroke_owned(
      std::vector<PointCloudPoint>(existing.begin(), existing.end()), stroke,
      settings, seed, create_id);
}

std::optional<std::vector<PointCloudPoint>> apply_point_cloud_stroke_owned(
    std::vector<PointCloudPoint> existing, std::span<const Point> stroke,
    const PointCloudBrushSettings& settings, std::int32_t seed,
    const PointCloudIdFactory& create_id, PointCloudStrokeCache* cache) {
  if (stroke.empty() || !create_id ||
      std::ranges::any_of(stroke, [](Point value) { return !bounded(value); }) ||
      !is_finite(settings.radius) || settings.radius <= 0.0 ||
      !is_finite(settings.spacing) || settings.spacing <= 0.0 ||
      !is_finite(settings.density) || settings.density < 0.0 ||
      !is_finite(settings.strength) || settings.strength < 0.0 || settings.strength > 1.0 ||
      !is_finite(settings.flow) || settings.flow < 0.0 || settings.flow > 1.0 ||
      !is_finite(settings.randomness) || settings.randomness < 0.0 || settings.randomness > 1.0 ||
      !is_finite(settings.rotation) || !is_finite(settings.value) ||
      settings.value < 0.0 || settings.value > 1.0 ||
      !is_finite(settings.value_randomness) || settings.value_randomness < 0.0 ||
      settings.value_randomness > 1.0 ||
      existing.size() > kMaximumPointCloudPoints)
    return std::nullopt;

  std::vector<PointCloudPoint> result = std::move(existing);
  if (settings.mode == PointCloudBrushMode::place) {
    std::unordered_set<std::string> ids;
    if (!cache) {
      ids.reserve(result.size() + stroke.size());
      for (const auto& point : result) ids.insert(point.id.text());
    }
    for (std::size_t ordinal = 0; ordinal < stroke.size() &&
         result.size() < kMaximumPointCloudPoints; ++ordinal) {
      PointCloudPoint point{
          create_id(ordinal), stroke[ordinal], settings.rotation, settings.value};
      const bool duplicate = cache ? cache->contains_identity(point.id.text())
                                   : !ids.insert(point.id.text()).second;
      if (!is_uuid_v7(point.id.text()) || duplicate) return std::nullopt;
      result.push_back(std::move(point));
      if (cache) cache->add(result.back());
    }
    return result;
  }

  std::optional<SpatialIndex> index;
  if (settings.mode != PointCloudBrushMode::spray)
    index.emplace(result, std::max(settings.radius, settings.spacing));
  if (settings.mode == PointCloudBrushMode::grab) {
    const Point start = stroke.front(), end = stroke.back();
    const Point delta{end.x - start.x, end.y - start.y};
    const auto targets = index->query(start, settings.radius);
    std::unordered_set<std::size_t> target_set(targets.begin(), targets.end());
    for (std::size_t i = 0; i < result.size(); ++i) {
      if (!target_set.contains(i)) continue;
      const double distance = std::hypot(result[i].position.x - start.x,
                                         result[i].position.y - start.y);
      const double falloff = std::max(0.0, 1.0 - distance / settings.radius);
      result[i].position.x += delta.x * falloff;
      result[i].position.y += delta.y * falloff;
      if (!bounded(result[i].position)) return std::nullopt;
    }
    return result;
  }

  if (settings.mode == PointCloudBrushMode::erase) {
    const auto targets = affected(*index, stroke, settings.radius);
    std::vector<PointCloudPoint> kept;
    kept.reserve(result.size());
    for (std::size_t ordinal = 0; ordinal < result.size(); ++ordinal)
      if (!targets.contains(ordinal) ||
          identity_random(seed, result[ordinal].id.text()) >= settings.strength)
        kept.push_back(std::move(result[ordinal]));
    return kept;
  }

  if (settings.mode == PointCloudBrushMode::value) {
    const auto targets = affected(*index, stroke, settings.radius);
    for (std::size_t i = 0; i < result.size(); ++i) {
      if (!targets.contains(i)) continue;
      const double variation = (identity_random(seed, result[i].id.text()) * 2.0 - 1.0) *
          settings.value_randomness;
      const double target = std::clamp(settings.value + variation, 0.0, 1.0);
      result[i].value += (target - result[i].value) * settings.flow;
    }
    return result;
  }

  if (settings.mode == PointCloudBrushMode::orient) {
    if (stroke.size() < 2) return result;
    std::unordered_map<std::size_t, double> targets;
    for (const auto& sample : resample(stroke, std::max(0.5, settings.radius * 0.5)))
      for (const auto ordinal : index->query(sample.point, settings.radius))
        targets[ordinal] = sample.rotation;
    const double amount = settings.strength * settings.flow;
    for (const auto& [ordinal, tangent] : targets) {
      const double variation = (identity_random(seed, result[ordinal].id.text()) * 2.0 - 1.0) *
          180.0 * settings.randomness;
      const auto previous_rotation=result[ordinal].rotation;
      result[ordinal].rotation = normalize_angle(result[ordinal].rotation +
          normalize_angle(tangent + variation - result[ordinal].rotation) * amount);
      if(auto& linear=result[ordinal].linear;linear) {
        const double angle=(result[ordinal].rotation-previous_rotation)*std::numbers::pi/180.;
        const auto old=*linear;const double c=std::cos(angle),s=std::sin(angle);
        *linear={c*old[0]-s*old[1],s*old[0]+c*old[1],c*old[2]-s*old[3],s*old[2]+c*old[3]};
      }
    }
    return result;
  }

  if (settings.mode == PointCloudBrushMode::relax) {
    const auto targets = affected(*index, stroke, settings.radius);
    const double desired = std::max(0.5, settings.spacing);
    for (const auto ordinal : targets) {
      double push_x{}, push_y{};
      const auto original = index->position(ordinal);
      for (const auto neighbor : index->query(original, desired)) {
        if (neighbor == ordinal) continue;
        const auto neighbor_position = index->position(neighbor);
        double dx = original.x - neighbor_position.x;
        double dy = original.y - neighbor_position.y;
        double distance = std::hypot(dx, dy);
        if (distance <= 1.0e-9) {
          const double angle = identity_random(static_cast<std::int32_t>(ordinal),
                                                result[ordinal].id.text()) *
              std::numbers::pi * 2.0;
          dx = std::cos(angle); dy = std::sin(angle); distance = 1.0;
        }
        const double overlap = desired - distance;
        if (overlap > 0.0) {
          push_x += dx / distance * overlap * 0.5;
          push_y += dy / distance * overlap * 0.5;
        }
      }
      const double length = std::hypot(push_x, push_y);
      const double scale = length > desired * 0.5 ? desired * 0.5 / length : 1.0;
      result[ordinal].position.x += push_x * scale * settings.flow;
      result[ordinal].position.y += push_y * scale * settings.flow;
      if (!bounded(result[ordinal].position)) return std::nullopt;
    }
    return result;
  }

  PointCloudStrokeCache fallback_cache;
  if (settings.mode == PointCloudBrushMode::spray && !cache) {
    fallback_cache.reset(result, std::max(0.5, settings.spacing * 0.25));
    cache = &fallback_cache;
  }
  std::unordered_set<std::string> ids;
  if (!cache) {
    ids.reserve(result.size());
    for (const auto& point : result) ids.insert(point.id.text());
  }
  const auto append = [&](Point position, double rotation,
                          std::size_t accepted) -> bool {
    if (result.size() >= kMaximumPointCloudPoints || !bounded(position)) return false;
    PointCloudPoint point{
        create_id(accepted), position, rotation, settings.value};
    const bool duplicate = cache ? cache->contains_identity(point.id.text())
                                 : !ids.insert(point.id.text()).second;
    if (!is_uuid_v7(point.id.text()) || duplicate) return false;
    result.push_back(std::move(point));
    if (cache) cache->add(result.back());
    return true;
  };

  if (settings.mode == PointCloudBrushMode::draw) {
    const double minimum = std::max(0.5, settings.spacing * 0.5);
    DynamicPointIndex generated(minimum);
    std::size_t accepted_count{};
    for (const auto& sample : resample(stroke, settings.spacing)) {
      if (!index->query(sample.point, minimum).empty() ||
          generated.any_near(sample.point, minimum)) continue;
      if (append(sample.point,
                 settings.orient_to_stroke ? sample.rotation : settings.rotation,
                 accepted_count)) {
        generated.add(sample.point); ++accepted_count;
      }
    }
    return result;
  }

  // Spray: deterministic area-density stamps with minimum spacing.
  const double minimum = std::max(0.5, settings.spacing * 0.25);
  DynamicPointIndex generated(minimum);
  const auto stamps = resample(stroke, std::max({1.0e-6, settings.radius * 0.5, minimum}));
  const double expected = std::numbers::pi * settings.radius * settings.radius *
      settings.density / 10000.0;
  std::size_t accepted_count{};
  for (std::size_t stamp = 0; stamp < stamps.size() &&
       result.size() < kMaximumPointCloudPoints; ++stamp) {
    const auto whole = static_cast<std::size_t>(std::floor(expected));
    const auto candidates = whole +
        (random_unit(seed, static_cast<std::uint32_t>(stamp)) < expected - whole ? 1U : 0U);
    for (std::size_t candidate = 0; candidate < candidates &&
         result.size() < kMaximumPointCloudPoints; ++candidate) {
      const double distance = std::sqrt(random_unit(seed, static_cast<std::uint32_t>(stamp),
          static_cast<std::uint32_t>(candidate), 1)) * settings.radius;
      const double angle = random_unit(seed, static_cast<std::uint32_t>(stamp),
          static_cast<std::uint32_t>(candidate), 2) * std::numbers::pi * 2.0;
      const Point point{stamps[stamp].point.x + std::cos(angle) * distance,
                        stamps[stamp].point.y + std::sin(angle) * distance};
      const bool occupied = cache ? cache->any_near(point, minimum) : false;
      if (occupied || generated.any_near(point, minimum)) continue;
      if (append(point, settings.orient_to_stroke ? stamps[stamp].rotation : settings.rotation,
                 accepted_count)) {
        generated.add(point); ++accepted_count;
      }
    }
  }
  return result;
}

}  // namespace vecto::core
