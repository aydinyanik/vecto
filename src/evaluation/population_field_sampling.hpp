#pragma once
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/core/population_field_settings.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <numbers>
#include <map>
#include <vector>

namespace vecto::core {
struct FieldPoint final {
  SpatialPoint position;
  double radius{}; // document units; zero means use the Field radius
  ParticleIdentity identity{};
};
// Balanced immutable spatial index. Each subtree stores its largest source
// radius, so varying radii and Maximum overlap do not require all-pairs scans.
class PointFieldIndex final {
  struct Node { FieldPoint point; double maximum_radius{}; int left{-1}, right{-1}; unsigned axis{}; };
  std::vector<Node> nodes_;
  static double component(SpatialPoint p, unsigned axis) noexcept { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }
  int build(std::span<FieldPoint> points, unsigned depth) {
    if (points.empty()) return -1;
    const auto middle = points.size() / 2;
    const auto axis = depth % 3;
    std::nth_element(points.begin(), points.begin() + middle, points.end(), [axis](const auto& a, const auto& b) {
      return component(a.position, axis) < component(b.position, axis);
    });
    const auto index = static_cast<int>(nodes_.size());
    nodes_.push_back({points[middle], points[middle].radius, -1, -1, axis});
    const auto left = build(points.first(middle), depth + 1);
    const auto right = build(points.subspan(middle + 1), depth + 1);
    auto& node = nodes_[static_cast<std::size_t>(index)]; node.left = left; node.right = right;
    for (const auto child : {left, right}) if (child >= 0)
      node.maximum_radius = std::max(node.maximum_radius, nodes_[static_cast<std::size_t>(child)].maximum_radius);
    return index;
  }
  void query(int index, SpatialPoint position, double radius, bool source_radius,
             const ParticleIdentity* self, double& result) const noexcept {
    if (index < 0 || result >= 1) return;
    const auto& node = nodes_[static_cast<std::size_t>(index)];
    const auto& point = node.point;
    const auto reach = source_radius && point.radius > 0 ? point.radius : radius;
    if (!self || !point.identity.origin || point.identity != *self) {
      const auto distance = std::hypot(position.x-point.position.x, position.y-point.position.y, position.z-point.position.z);
      result = std::max(result, std::clamp(1-distance/reach, 0.0, 1.0));
    }
    const auto delta = component(position, node.axis)-component(point.position, node.axis);
    const int near = delta < 0 ? node.left : node.right, far = delta < 0 ? node.right : node.left;
    query(near, position, radius, source_radius, self, result);
    if (far >= 0) {
      const auto maximum = source_radius ? std::max(radius, nodes_[static_cast<std::size_t>(far)].maximum_radius) : radius;
      if (std::abs(delta) < maximum*(1-result)) query(far, position, radius, source_radius, self, result);
    }
  }
 public:
  explicit PointFieldIndex(std::vector<FieldPoint> points) {
    std::erase_if(points, [](const auto& point) { return !std::isfinite(point.position.x) ||
        !std::isfinite(point.position.y) || !std::isfinite(point.position.z) || !std::isfinite(point.radius) || point.radius < 0; });
    nodes_.reserve(points.size()); build(points, 0);
  }
  double sample(SpatialPoint position, const PopulationFieldSettings& settings, const ParticleIdentity* self = nullptr) const noexcept {
    double result{};
    if (!nodes_.empty()) query(0, position, settings.radius, settings.use_source_radius, settings.exclude_self ? self : nullptr, result);
    return result;
  }
};
inline SpatialPoint particle_field_position(const Particle& p, Point origin, double units) noexcept {
  return {origin.x+p.position.x*units, origin.y+p.position.y*units, p.position.z*units};
}
inline std::shared_ptr<const PointFieldIndex> particle_field_points(std::span<const Particle> particles, Point origin, double units) {
  std::vector<FieldPoint> points; points.reserve(particles.size());
  std::map<const ParticlePrototype*,double> radii;
  for (const auto& p : particles) {
    double radius{};
    if (p.prototype) {
      auto [cached,inserted]=radii.try_emplace(p.prototype.get());
      if (inserted) {
        auto& value=cached->second;value=p.prototype->circle_radius;
        if (value<=0) for (const auto& piece:p.prototype->collision_pieces)
          for (const auto point:piece) value=std::max(value,std::hypot(point.x,point.y));
        if (value<=0 && p.prototype->items) for (const auto& item:*p.prototype->items) if (item.path) {
          const auto bounds=item.path->bounds;
          for (const auto x:{bounds.x,bounds.x+bounds.width}) for (const auto y:{bounds.y,bounds.y+bounds.height}) {
            const auto point=transform_point(item.world_matrix,{x,y});value=std::max(value,std::hypot(point.x,point.y));
          }
        }
      }
      radius=cached->second;
    }
    points.push_back({particle_field_position(p, origin, units), radius*std::abs(p.scale), p.id});
  }
  return std::make_shared<PointFieldIndex>(std::move(points));
}
struct ParticleFieldSample final {
  const Particle& particle; // immutable tick-start copy, including prior mapped appearance
  const PointFieldIndex* points{};
  double seconds{};
  Point origin{};
  double units_per_meter{100};
  const std::map<std::string,std::shared_ptr<const PointFieldIndex>,std::less<>>* populations{};
  const PointFieldIndex* point_source(const Uuid& source) const noexcept {
    if (source==particle.id.system()) return points;
    if (populations) if (const auto found=populations->find(source.text());found!=populations->end()) return found->second.get();
    return nullptr;
  }
};
inline double particle_field_color(Color color, ParticleFieldComponent component) noexcept {
  color = color_in_space(color, ColorSpace::srgb);
  const auto r = color.red, g = color.green, b = color.blue;
  const auto high = std::max({r,g,b}), low = std::min({r,g,b}), delta = high-low;
  switch (component) {
    case ParticleFieldComponent::red: case ParticleFieldComponent::x: return r;
    case ParticleFieldComponent::green: case ParticleFieldComponent::y: return g;
    case ParticleFieldComponent::blue: case ParticleFieldComponent::z: return b;
    case ParticleFieldComponent::alpha: return color.alpha;
    case ParticleFieldComponent::lightness: return (high+low)*.5;
    case ParticleFieldComponent::saturation: return delta > 0 ? delta / (1-std::abs(high+low-1)) : 0;
    case ParticleFieldComponent::hue: {
      if (delta <= 0) return 0;
      const auto hue = high == r ? (g-b)/delta : high == g ? (b-r)/delta+2 : (r-g)/delta+4;
      return (hue < 0 ? hue+6 : hue)/6;
    }
    default: {
      const auto linear = color_in_space(color, ColorSpace::linear_srgb);
      return .2126*linear.red+.7152*linear.green+.0722*linear.blue;
    }
  }
}
inline double sample_particle_property(const PopulationFieldSettings& settings, const ParticleFieldSample& sample) noexcept {
  const auto& p = sample.particle;
  const bool initial = settings.state == ParticleFieldState::initial;
  const auto vector = [&](SpatialPoint value) {
    if (settings.component == ParticleFieldComponent::x) return value.x;
    if (settings.component == ParticleFieldComponent::y) return value.y;
    if (settings.component == ParticleFieldComponent::z) return value.z;
    return std::hypot(value.x,value.y,value.z);
  };
  const double age = std::max(0.0, sample.seconds-p.birth_time);
  double value{};
  switch (settings.attribute) {
    case ParticleFieldAttribute::age: value=age; break;
    case ParticleFieldAttribute::normalized_age: value=p.lifetime>0 ? age/p.lifetime : 0; break;
    case ParticleFieldAttribute::lifetime: value=p.lifetime; break;
    case ParticleFieldAttribute::remaining_life: value=std::max(0.0,p.lifetime-age); break;
    case ParticleFieldAttribute::position: value=vector(particle_field_position(p,sample.origin,sample.units_per_meter)); break;
    case ParticleFieldAttribute::velocity: value=vector(p.velocity); break; // m/s
    case ParticleFieldAttribute::acceleration: value=vector(p.acceleration); break; // m/s², completed tick
    case ParticleFieldAttribute::size: value=initial?p.initial_scale:p.scale; break;
    case ParticleFieldAttribute::rotation: value=p.rotation*180/std::numbers::pi; break;
    case ParticleFieldAttribute::angular_velocity: value=p.angular_velocity*180/std::numbers::pi; break;
    case ParticleFieldAttribute::color: value=particle_field_color(initial?p.initial_color:p.color,settings.component); break;
    case ParticleFieldAttribute::opacity: value=initial?p.initial_opacity:p.opacity; break;
    case ParticleFieldAttribute::mass: value=p.mass; break;
    case ParticleFieldAttribute::inertia: value=p.inertia; break;
    case ParticleFieldAttribute::stable_random: value=particle_random(p.id,0,0x6669656c64ULL); break;
  }
  if (!std::isfinite(value)) return 0;
  if (settings.input_low == settings.input_high) return value >= settings.input_high ? 1 : 0;
  return std::clamp((value-settings.input_low)/(settings.input_high-settings.input_low),0.0,1.0);
}
} // namespace vecto::core
