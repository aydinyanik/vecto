#include "catcher_shadow_source.hpp"

#include "scene.hpp"
#include "solid_frame_input.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace vecto::solid {
namespace {
// A point in a catcher's frame: x along the quad's x, y along the quad's z (both world
// units from the catcher's centre), z the height above its front.
using Point = glm::dvec3;
using Triangle = std::array<Point, 3>;

// Instances whose every vertex lies this close to the catcher (world units: one artboard
// pixel) are flat artwork on it, not casters. Geometry up to this far behind the catcher
// still touches it: a solid resting on the authored plane lies a hair behind the catcher,
// which is traced slightly in front of that plane.
constexpr double kContact = kWorldUnitsPerPixel;
// Light rays are cut this close to the light's height, which bounds the projection scale.
constexpr double kLightClip = .98;
constexpr double kPi = 3.14159265358979323846;

double luminance(Vec3 color) {
  return .2126 * color.x + .7152 * color.y + .0722 * color.z;
}

glm::dvec3 world(Vec3 value) {
  return {value.x, value.y, value.z};
}

glm::dvec3 column(const Transform& transform, unsigned index) {
  const auto* m = transform.values;
  return {m[index], m[4 + index], m[8 + index]};
}

glm::dvec3 apply(const Transform& transform, Vec3 point) {
  const auto* m = transform.values;
  return {m[0] * point.x + m[1] * point.y + m[2] * point.z + m[3],
          m[4] * point.x + m[5] * point.y + m[6] * point.z + m[7],
          m[8] * point.x + m[9] * point.y + m[10] * point.z + m[11]};
}

// A catcher's plane. Its instance maps the unit quad (local x, z in [-1, 1], normal +y)
// onto the plane; quad +y is the plane's local +Z, so its front faces the other way.
struct Frame final {
  glm::dvec3 origin, x_axis, y_axis, normal;
  double half_width{}, half_height{};

  Point local(const glm::dvec3& value) const {
    const auto offset = value - origin;
    return {glm::dot(offset, x_axis), glm::dot(offset, y_axis), glm::dot(offset, normal)};
  }
  glm::dvec3 world_at(double x, double y) const {
    return origin + x * x_axis + y * y_axis;
  }
};

std::optional<Frame> catcher_frame(const Instance& instance) {
  const auto& transform = instance.world_from_local;
  const auto x = column(transform, 0);
  const auto y = column(transform, 1);
  const auto z = column(transform, 2);
  const double width = glm::length(x);
  const double height = glm::length(z);
  const double depth = glm::length(y);
  if (!(width > 0) || !(height > 0) || !(depth > 0)) return std::nullopt;
  return Frame{column(transform, 3), x / width, z / height, -y / depth, width, height};
}

struct Box final {
  double x0{std::numeric_limits<double>::infinity()}, y0{x0};
  double x1{-x0}, y1{-x0};

  bool empty() const { return !(x0 <= x1) || !(y0 <= y1); }
  void add(double x, double y) {
    x0 = std::min(x0, x);
    y0 = std::min(y0, y);
    x1 = std::max(x1, x);
    y1 = std::max(y1, y);
  }
  void add(const Box& other) {
    if (other.empty()) return;
    add(other.x0, other.y0);
    add(other.x1, other.y1);
  }
  Box grown(double margin) const {
    if (empty()) return *this;
    return {x0 - margin, y0 - margin, x1 + margin, y1 + margin};
  }
  Box intersected(const Box& other) const {
    return {std::max(x0, other.x0), std::max(y0, other.y0), std::min(x1, other.x1), std::min(y1, other.y1)};
  }
};

// A convex polygon of at most a triangle cut by two parallel planes.
struct Polygon final {
  std::array<Point, 6> points{};
  unsigned count{};
};

// Keeps the part of `input` where sign * (z - limit) >= 0 (Sutherland-Hodgman).
Polygon clip(const Polygon& input, double limit, double sign) {
  Polygon output;
  for (unsigned i = 0; i < input.count; ++i) {
    const auto& a = input.points[i];
    const auto& b = input.points[(i + 1) % input.count];
    const double da = sign * (a.z - limit);
    const double db = sign * (b.z - limit);
    if (da >= 0) output.points[output.count++] = a;
    if ((da >= 0) != (db >= 0)) output.points[output.count++] = a + (b - a) * (da / (da - db));
  }
  return output;
}

// Visits every texel whose centre lies in the triangle (u, v in texels) with the
// barycentric interpolation of each vertex's third component.
template <class Visit>
void rasterize(const Triangle& t, unsigned width, unsigned height, Visit&& visit) {
  const auto edge = [](const Point& a, const Point& b, double x, double y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
  };
  const double area = edge(t[0], t[1], t[2].x, t[2].y);
  if (!(std::abs(area) > 1e-12)) return;
  const double low_x = std::min({t[0].x, t[1].x, t[2].x});
  const double high_x = std::max({t[0].x, t[1].x, t[2].x});
  const double low_y = std::min({t[0].y, t[1].y, t[2].y});
  const double high_y = std::max({t[0].y, t[1].y, t[2].y});
  if (high_x < 0 || high_y < 0 || low_x > width || low_y > height) return;
  const int first_x = std::max(0, int(std::ceil(low_x - .5)));
  const int last_x = std::min(int(width) - 1, int(std::floor(high_x - .5)));
  const int first_y = std::max(0, int(std::ceil(low_y - .5)));
  const int last_y = std::min(int(height) - 1, int(std::floor(high_y - .5)));
  constexpr double kInside = -1e-9;
  for (int y = first_y; y <= last_y; ++y) {
    const double py = y + .5;
    for (int x = first_x; x <= last_x; ++x) {
      const double px = x + .5;
      const double w0 = edge(t[1], t[2], px, py) / area;
      const double w1 = edge(t[2], t[0], px, py) / area;
      const double w2 = 1 - w0 - w1;
      if (w0 < kInside || w1 < kInside || w2 < kInside) continue;
      visit(std::size_t(y) * width + std::size_t(x), w0 * t[0].z + w1 * t[1].z + w2 * t[2].z);
    }
  }
}

bool casts(const Scene& scene, const Instance& instance) {
  if (instance.shadow_catcher || instance.camera_proxy || instance.light_index != ~0u) return false;
  if (!(instance.visibility_mask & kVisibilityPhysical) || (instance.hidden_rays & kHiddenShadow)) return false;
  return scene.materials.at(instance.material).opacity > 0 && instance.opacity > 0;
}

// The casters of one catcher, clipped to its front (heights clamped to >= 0).
struct Casters final {
  std::vector<Triangle> triangles;
  Box footprint;
  double tallest{};
};

// Calls `visit` with every caster triangle in the catcher's frame.
template <class Visit>
void for_each_caster(const Scene& scene, const Frame& frame, Visit&& visit) {
  std::vector<Point> points;
  for (const auto& instance : scene.instances) {
    if (!casts(scene, instance)) continue;
    const auto& mesh = *scene.meshes.at(instance.mesh);
    points.clear();
    double farthest = -std::numeric_limits<double>::infinity();
    for (const auto vertex : mesh.vertices) {
      points.push_back(frame.local(apply(instance.world_from_local, vertex)));
      farthest = std::max(farthest, points.back().z);
    }
    // Flat artwork on the catcher, or nothing in front of it.
    if (farthest < kContact) continue;
    for (const auto& triangle : mesh.triangles) {
      Polygon polygon;
      polygon.points[0] = points[triangle.a];
      polygon.points[1] = points[triangle.b];
      polygon.points[2] = points[triangle.c];
      polygon.count = 3;
      if (std::max({polygon.points[0].z, polygon.points[1].z, polygon.points[2].z}) < -kContact) continue;
      visit(polygon);
    }
  }
}

Casters orthographic_casters(const Scene& scene, const Frame& frame) {
  Casters result;
  for_each_caster(scene, frame, [&](const Polygon& source) {
    auto polygon = clip(source, -kContact, 1);
    for (unsigned i = 0; i < polygon.count; ++i) {
      auto& point = polygon.points[i];
      point.z = std::max(point.z, 0.);
      result.footprint.add(point.x, point.y);
      result.tallest = std::max(result.tallest, point.z);
    }
    for (unsigned i = 2; i < polygon.count; ++i)
      result.triangles.push_back({polygon.points[0], polygon.points[i - 1], polygon.points[i]});
  });
  return result;
}

// Casters projected from the light's centre onto the plane; z keeps each point's height.
Casters projected_casters(const Scene& scene, const Frame& frame, const Point& light) {
  Casters result;
  for_each_caster(scene, frame, [&](const Polygon& source) {
    auto polygon = clip(clip(source, -kContact, 1), light.z * kLightClip, -1);
    for (unsigned i = 0; i < polygon.count; ++i) {
      auto& point = polygon.points[i];
      point.z = std::max(point.z, 0.);
      const double scale = light.z / (light.z - point.z);
      point.x = light.x + (point.x - light.x) * scale;
      point.y = light.y + (point.y - light.y) * scale;
      result.footprint.add(point.x, point.y);
      result.tallest = std::max(result.tallest, point.z);
    }
    for (unsigned i = 2; i < polygon.count; ++i)
      result.triangles.push_back({polygon.points[0], polygon.points[i - 1], polygon.points[i]});
  });
  return result;
}

// Mean radiance of the sky over all directions (luminance). The neutral sky is zero when
// an authored environment source replaced it.
double sky_radiance(const Scene& scene) {
  double radiance = luminance({(scene.environment_low.x + scene.environment_high.x) / 2,
                               (scene.environment_low.y + scene.environment_high.y) / 2,
                               (scene.environment_low.z + scene.environment_high.z) / 2});
  for (const auto& environment : scene.environments) {
    const auto* map = environment.map.get();
    if (!map || !map->width || !map->height) continue;
    // Strided: the weighting only needs the map's overall brightness.
    const unsigned step_x = std::max(1u, map->width / 256);
    const unsigned step_y = std::max(1u, map->height / 128);
    double sum = 0;
    double weights = 0;
    for (unsigned y = 0; y < map->height; y += step_y) {
      const double weight = std::sin(kPi * (y + .5) / map->height);
      for (unsigned x = 0; x < map->width; x += step_x) {
        sum += weight * luminance(map->pixels[std::size_t(y) * map->width + x]);
        weights += weight;
      }
    }
    if (weights > 0) radiance += environment.gain * sum / weights;
  }
  return std::max(radiance, 0.);
}

struct LightPlan final {
  Point center;
  double size{};
  double irradiance{};
};

// The light's irradiance at `point` on the catcher (luminance), zero when it does not
// reach it: behind the plane, facing away or outside its spread.
std::optional<LightPlan> light_plan(const Scene& scene, const AreaLight& light, const Frame& frame,
                                    const glm::dvec3& point) {
  const auto center = frame.local(world(light.center));
  if (!(center.z > 0) || light.instance >= scene.instances.size()) return std::nullopt;
  const auto& material = scene.materials.at(scene.instances[light.instance].material);
  const double radiance = luminance(material.emission);
  const auto toward = world(light.center) - point;
  const double distance = glm::length(toward);
  if (!(radiance > 0) || !(distance > 0)) return std::nullopt;
  const auto direction = toward / distance;
  const double emitted = -glm::dot(glm::normalize(world(light.normal)), direction);
  const double received = glm::dot(frame.normal, direction);
  if (!(emitted > 0) || emitted < light.spread_cosine || !(received > 0)) return std::nullopt;
  const double irradiance = radiance * light.area * emitted * received / (distance * distance);
  return LightPlan{center, std::sqrt(std::max(double(light.area), 0.)), irradiance};
}

std::optional<CatcherShadowSource> build_source(const Scene& scene, const Instance& catcher, const SolidCatcher& input,
                                                double sky) {
  const auto frame = catcher_frame(catcher);
  if (!frame) return std::nullopt;
  const auto& material = scene.materials.at(catcher.material);
  const double opacity = material.opacity * catcher.primary_opacity;
  if (!(opacity > 0)) return std::nullopt;

  const auto ortho = orthographic_casters(scene, *frame);
  if (ortho.triangles.empty()) return std::nullopt;
  const Box surface{-frame->half_width, -frame->half_height, frame->half_width, frame->half_height};
  // Irradiance is weighed where the casters meet the catcher.
  const auto reference = ortho.footprint.intersected(surface);
  const auto point = reference.empty()
      ? frame->world_at(0, 0)
      : frame->world_at((reference.x0 + reference.x1) / 2, (reference.y0 + reference.y1) / 2);

  std::vector<LightPlan> plans;
  for (const auto& light : scene.lights)
    if (const auto plan = light_plan(scene, light, *frame, point)) plans.push_back(*plan);
  std::ranges::sort(plans, std::ranges::greater{}, &LightPlan::irradiance);
  if (plans.size() > kCatcherShadowMaxLights) plans.resize(kCatcherShadowMaxLights);
  double total = kPi * sky;
  for (const auto& plan : plans) total += plan.irradiance;
  // Nothing lights the catcher, so nothing can shadow it.
  if (!(total > 0)) return std::nullopt;

  CatcherShadowSource source;
  source.owner = input.owner;
  source.participant = input.participant;
  source.opacity = float(std::min(opacity, 1.));
  source.shadows_on_transparent = catcher.shadows_on_transparent;
  source.tallest = float(ortho.tallest);
  source.sky_weight = float(kPi * sky / total);
  source.ao_strength = material.ao_strength;
  source.ao_radius = material.ao_radius;
  // The sky search reaches twice the tallest caster, at most the catcher's half extent.
  const double search = std::min(2 * ortho.tallest, std::max(frame->half_width, frame->half_height));
  source.search_radius = float(search);

  Box reach = ortho.footprint.grown(std::max(search, double(material.ao_radius)));
  Box casters = ortho.footprint;
  double margin = search;
  std::vector<Casters> projected;
  for (const auto& plan : plans) {
    projected.push_back(projected_casters(scene, *frame, plan.center));
    const auto& shadow = projected.back();
    if (shadow.triangles.empty()) continue;
    // The widest penumbra of this light, as the shader estimates it from blocker height.
    const double ratio = std::min(shadow.tallest / plan.center.z, kLightClip);
    const double penumbra = std::min(plan.size * ratio / (1 - ratio), std::max(search, plan.size));
    reach.add(shadow.footprint.grown(penumbra));
    casters.add(shadow.footprint);
    margin = std::max(margin, penumbra);
  }
  const auto visible = reach.intersected(surface);
  if (visible.empty()) return std::nullopt;
  // Texels the shader may sample around the visible part; past the casters they are empty.
  auto domain = visible.grown(margin).intersected(casters);
  domain.add(visible);

  const double extent = std::max(domain.x1 - domain.x0, domain.y1 - domain.y0);
  if (!(extent > 0)) return std::nullopt;
  const double texel = extent / kCatcherShadowMaxSide;
  source.width = std::clamp(unsigned(std::ceil((domain.x1 - domain.x0) / texel)), 1u, kCatcherShadowMaxSide);
  source.height = std::clamp(unsigned(std::ceil((domain.y1 - domain.y0) / texel)), 1u, kCatcherShadowMaxSide);
  domain.x1 = domain.x0 + source.width * texel;
  domain.y1 = domain.y0 + source.height * texel;
  source.texel = float(texel);
  source.domain = {float(domain.x0 / frame->half_width), float(domain.y0 / frame->half_height),
                   float(domain.x1 / frame->half_width), float(domain.y1 / frame->half_height)};

  const auto texels = std::size_t(source.width) * source.height;
  const auto to_texels = [&](Triangle triangle) {
    for (auto& point : triangle) {
      point.x = (point.x - domain.x0) / texel;
      point.y = (point.y - domain.y0) / texel;
    }
    return triangle;
  };
  source.lowest.assign(texels, std::numeric_limits<float>::infinity());
  source.highest.assign(texels, -1.f);
  for (const auto& triangle : ortho.triangles) {
    rasterize(to_texels(triangle), source.width, source.height, [&](std::size_t index, double value) {
      source.lowest[index] = std::min(source.lowest[index], float(value));
      source.highest[index] = std::max(source.highest[index], float(value));
    });
  }
  for (std::size_t index = 0; index < texels; ++index) {
    if (source.highest[index] > 0) continue;
    source.lowest[index] = 0;
    source.highest[index] = 0;
  }

  for (std::size_t k = 0; k < plans.size(); ++k) {
    CatcherShadowLight light;
    light.height = float(plans[k].center.z);
    light.size = float(plans[k].size);
    light.weight = float(plans[k].irradiance / total);
    light.highest = float(projected[k].tallest);
    light.blocker.assign(texels, -1.f);
    const double height = plans[k].center.z;
    for (auto triangle : projected[k].triangles) {
      // Height is not linear across the projection; 1 / (light height - height) is.
      for (auto& vertex : triangle) vertex.z = 1 / (height - vertex.z);
      rasterize(to_texels(triangle), source.width, source.height, [&](std::size_t index, double value) {
        const auto blocker = float(std::max(height - 1 / value, 0.));
        auto& stored = light.blocker[index];
        stored = stored < 0 ? blocker : std::min(stored, blocker);
      });
    }
    source.lights.push_back(std::move(light));
  }
  return source;
}
}  // namespace

std::uint64_t catcher_shadow_key(const Scene& scene, std::span<const SolidCatcher> catchers) {
  std::uint64_t hash = 1469598103934665603ULL;
  const auto add = [&](const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ULL;
  };
  const auto value = [&](const auto& item) { add(&item, sizeof(item)); };
  for (const auto& catcher : catchers) {
    const auto owner = catcher.owner.text();
    add(owner.data(), owner.size());
    value(catcher.participant);
    value(catcher.plane.width);
    value(catcher.plane.height);
  }
  for (const auto& instance : scene.instances) {
    if (!instance.shadow_catcher && !casts(scene, instance) && instance.light_index == ~0u) continue;
    const auto& material = scene.materials.at(instance.material);
    const auto* mesh = scene.meshes.at(instance.mesh).get();
    value(mesh);
    value(instance.world_from_local.values);
    value(instance.shadow_catcher);
    value(instance.shadows_on_transparent);
    value(instance.primary_opacity);
    value(instance.opacity);
    value(material.opacity);
    value(material.emission);
    value(material.ao_strength);
    value(material.ao_radius);
  }
  for (const auto& light : scene.lights) {
    value(light.center);
    value(light.normal);
    value(light.area);
    value(light.instance);
    value(light.spread_cosine);
  }
  value(scene.environment_low);
  value(scene.environment_high);
  for (const auto& environment : scene.environments) {
    value(environment.map.get());
    value(environment.gain);
  }
  return hash;
}

std::shared_ptr<const CatcherShadowSet> build_catcher_shadows(const Scene& scene,
                                                              std::span<const SolidCatcher> catchers) {
  // SolidSceneCache appends one instance per catcher with an area, in input order.
  std::vector<const SolidCatcher*> sized;
  for (const auto& catcher : catchers)
    if (catcher.plane.width > 0 && catcher.plane.height > 0) sized.push_back(&catcher);
  if (sized.empty()) return {};
  const double sky = sky_radiance(scene);
  auto result = std::make_shared<CatcherShadowSet>();
  std::size_t next = 0;
  for (const auto& instance : scene.instances) {
    if (!instance.catcher_plane) continue;
    if (next >= sized.size()) break;
    if (auto source = build_source(scene, instance, *sized[next++], sky)) result->catchers.push_back(std::move(*source));
  }
  if (result->catchers.empty()) return {};
  return result;
}
}  // namespace vecto::solid
