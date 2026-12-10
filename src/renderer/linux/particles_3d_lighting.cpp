// Lighting shared by lit 3D particles and relit Gaussian Splats (particles_3d_lighting.hpp).
#include "particles_3d_lighting.hpp"

#include "solid/render/color.hpp"
#include "solid/render/environment_map.hpp"
#include "solid/render/environment_presets.hpp"
#include "solid/render/runtime_files.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <future>
#include <list>
#include <mutex>
#include <numbers>

namespace vecto::renderer::particles3d {
namespace {

using Vector3 = std::array<double, 3>;
Vector3 column(const core::SpatialMatrix& m, std::size_t c) {
  return {m.m[c], m.m[4 + c], m.m[8 + c]};
}
Vector3 cross(const Vector3& a, const Vector3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double dot(const Vector3& a, const Vector3& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
double length(const Vector3& a) {
  return std::sqrt(dot(a, a));
}

using Irradiance = std::array<float, 27>;

// The irradiance coefficients of `map` (any linear space, converted by `to709`): the radiance
// projected onto nine real spherical harmonics over the lat-long texels (each weighted by its
// solid angle), then convolved with the clamped cosine (bands scaled by pi, 2 pi / 3, pi / 4).
// Directions are the path tracer's unrotated environment frame (environment_transport.hpp).
Irradiance project_irradiance(const solid::EnvironmentMap& map, color::RgbMatrix to709) {
  std::array<double, 27> sum{};
  const double dphi = 2 * std::numbers::pi / map.width, dtheta = std::numbers::pi / map.height;
  for (unsigned y = 0; y < map.height; ++y) {
    const double theta = (y + 0.5) * dtheta, sine = std::sin(theta), cosine = std::cos(theta);
    const double weight = sine * dphi * dtheta;
    for (unsigned x = 0; x < map.width; ++x) {
      const double phi = (x + 0.5) * dphi - std::numbers::pi;
      const double dx = sine * std::cos(phi), dy = cosine, dz = sine * std::sin(phi);
      const std::array<double, 9> basis{0.282095,
                                        0.488603 * dy,
                                        0.488603 * dz,
                                        0.488603 * dx,
                                        1.092548 * dx * dy,
                                        1.092548 * dy * dz,
                                        0.315392 * (3 * dz * dz - 1),
                                        1.092548 * dx * dz,
                                        0.546274 * (dx * dx - dy * dy)};
      const auto rgb = solid::convert_rgb(map.pixels[std::size_t(y) * map.width + x], to709);
      for (std::size_t i = 0; i < 9; ++i) {
        sum[3 * i] += rgb.x * basis[i] * weight;
        sum[3 * i + 1] += rgb.y * basis[i] * weight;
        sum[3 * i + 2] += rgb.z * basis[i] * weight;
      }
    }
  }
  Irradiance result{};
  for (std::size_t i = 0; i < 9; ++i) {
    const double band = i == 0 ? std::numbers::pi : i < 4 ? 2 * std::numbers::pi / 3 : std::numbers::pi / 4;
    for (std::size_t c = 0; c < 3; ++c) result[3 * i + c] = float(sum[3 * i + c] * band);
  }
  return result;
}

std::shared_ptr<const Irradiance> decode_irradiance(core::EnvironmentSource kind,
                                                    std::shared_ptr<const core::ImageOriginal> image,
                                                    std::string name) {
  try {
    constexpr auto space = core::RenderingSpace::acescg;
    std::shared_ptr<const solid::EnvironmentMap> map;
    if (const auto preset = core::environment_preset_index(kind)) {
      map = solid::load_environment_preset(solid::solid_asset_directory(), *preset, space);
    } else if (image && !image->bytes.empty()) {
      map = solid::decode_environment(image->bytes, name, space);
    }
    if (!map || !map->width || !map->height || map->pixels.size() != std::size_t(map->width) * map->height) return nullptr;
    return std::make_shared<const Irradiance>(project_irradiance(*map, solid::rendering_to_rec709(space)));
  } catch (const std::exception&) {
    return nullptr;  // As in the path tracer: an undecodable environment gives no environment light.
  }
}

// Decoded environments, newest first. An entry keeps its source alive, so its identity
// (preset kind or Image file) cannot be reused by another source while cached.
struct Entry final {
  core::EnvironmentSource kind{};
  std::shared_ptr<const core::ImageOriginal> image;
  std::shared_future<std::shared_ptr<const Irradiance>> result;
};
struct Environments final {
  std::mutex mutex;
  std::list<Entry> entries;
};
Environments& environments() {
  static Environments cache;
  return cache;
}
constexpr std::size_t kEnvironmentCapacity = 8;

}  // namespace

std::uint32_t put_area_lights(std::span<std::uint32_t> words, std::span<const core::Layer3DFrameLight> lights,
                              const core::SpatialPoint& origin) {
  const auto put = [&](std::size_t at, double value) { words[at] = std::bit_cast<std::uint32_t>(float(value)); };
  std::uint32_t count = 0;
  for (const auto& light : lights) {
    if (count == kMaximumAreaLights || (count + 1) * kAreaLightWords > words.size()) break;
    const auto& w = light.world_from_local;
    const auto u = column(w, 0), v = column(w, 1), axis = column(w, 2);
    const double u_length = length(u), v_length = length(v);
    auto normal = cross(u, v);
    const double normal_length = length(normal);
    if (!(u_length > 0) || !(v_length > 0) || !(normal_length > 0)) continue;
    const double sign = dot(normal, axis) < 0 ? -1.0 : 1.0;
    const std::size_t at = kAreaLightWords * count++;
    put(at, w.m[3] - origin.x);
    put(at + 1, w.m[7] - origin.y);
    put(at + 2, w.m[11] - origin.z);
    for (std::size_t i = 0; i < 3; ++i) {
      put(at + 3 + i, sign * normal[i] / normal_length);
      put(at + 6 + i, u[i] / u_length);
      put(at + 9 + i, v[i] / v_length);
      put(at + 14 + i, light.flux[i]);
    }
    put(at + 12, 0.5 * light.width * u_length);
    put(at + 13, 0.5 * light.height * v_length);
    const double half = std::clamp(light.spread, 0.0, 180.0) * std::numbers::pi / 360;
    put(at + 17, light.spread >= 180 ? 0.0 : std::cos(half));
    put(at + 18, std::sin(half) * std::sin(half));
    put(at + 19, light.width * light.height * normal_length * kLayerMetresPerUnit * kLayerMetresPerUnit);
  }
  return count;
}

std::uint32_t put_shadow_catchers(std::span<std::uint32_t> words, std::span<const core::Layer3DFrameCatcher> catchers,
                                  const core::SpatialPoint& origin) {
  const auto put = [&](std::size_t at, double value) { words[at] = std::bit_cast<std::uint32_t>(float(value)); };
  std::uint32_t count = 0;
  for (const auto& catcher : catchers) {
    if (count == kMaximumCatcherRecords || (count + 1) * kCatcherRecordWords > words.size()) break;
    const auto& w = catcher.world_from_local;
    const auto u = column(w, 0), v = column(w, 1);
    const double u_length = length(u), v_length = length(v);
    const auto normal = cross(u, v);
    const double normal_length = length(normal);
    if (!(u_length > 0) || !(v_length > 0) || !(normal_length > 0)) continue;
    const std::size_t at = kCatcherRecordWords * count++;
    put(at, w.m[3] - origin.x);
    put(at + 1, w.m[7] - origin.y);
    put(at + 2, w.m[11] - origin.z);
    for (std::size_t i = 0; i < 3; ++i) {
      put(at + 3 + i, normal[i] / normal_length);
      put(at + 6 + i, u[i] / u_length);
      put(at + 9 + i, v[i] / v_length);
    }
    put(at + 12, 0.5 * catcher.width * u_length);
    put(at + 13, 0.5 * catcher.height * v_length);
    put(at + 14, catcher.opacity);
  }
  return count;
}

void put_environment(std::span<std::uint32_t> words, const core::Particle3DFrame& frame) {
  std::fill(words.begin(), words.begin() + kEnvironmentWords, 0U);
  if (!frame.environment || !frame.environment_irradiance) return;
  const auto put = [&](std::size_t at, double value) { words[at] = std::bit_cast<std::uint32_t>(float(value)); };
  words[0] = 1U;
  put(1, std::cos(frame.environment->rotation));
  put(2, std::sin(frame.environment->rotation));
  for (std::size_t i = 0; i < 27; ++i) put(3 + i, (*frame.environment_irradiance)[i] * frame.environment->gain);
}

bool particle_lit(const core::Particle3DFrame& frame) noexcept {
  return !frame.splats && frame.lit &&
         std::ranges::any_of(frame.looks, [](const core::Particle3DLook& look) { return look.light_response > 0; });
}

std::uint32_t append_particle_lighting(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame) {
  constexpr std::size_t kLightWords = 84, kEnvironment = 40, kEnvironmentLinear = 70;
  const auto block = static_cast<std::uint32_t>(table.size());
  table.resize(table.size() + kLightWords + kAreaLightWords * kMaximumAreaLights);
  const std::span words(table.data() + block, table.size() - block);
  const auto put = [&](std::size_t at, double value) { words[at] = std::bit_cast<std::uint32_t>(float(value)); };
  const auto& origin = frame.origin;
  // Sim world (and local) state to origin-relative layer space: the output transforms' rows.
  for (const auto& [at, output] : {std::pair{0U, &frame.output_from_world}, std::pair{12U, &frame.output_from_local}})
    for (std::size_t r = 0; r < 3; ++r) {
      for (std::size_t c = 0; c < 4; ++c) put(at + 4 * r + c, output->m[4 * r + c]);
      put(at + 4 * r + 3, output->m[4 * r + 3] - std::array{origin.x, origin.y, origin.z}[r]);
    }
  const auto view_to_world = core::inverse(frame.camera.world_to_view);
  const auto lens = core::camera_intrinsics(frame.camera);
  words[27] = lens.orthographic ? 1U : 0U;
  if (view_to_world) {
    const auto camera = view_to_world->map({});
    const auto axis = [&](core::SpatialPoint toward, double sign) {
      const auto end = view_to_world->map(toward);
      Vector3 d{end.x - camera.x, end.y - camera.y, end.z - camera.z};
      const double size = std::max(length(d), 1e-30);
      return Vector3{sign * d[0] / size, sign * d[1] / size, sign * d[2] / size};
    };
    put(24, camera.x - origin.x);
    put(25, camera.y - origin.y);
    put(26, camera.z - origin.z);
    // Image axes: projection_rows maps view x and y to pixels through fx and fy.
    const auto forward = axis({0, 0, 1}, 1), right = axis({1, 0, 0}, lens.fx < 0 ? -1 : 1),
               down = axis({0, 1, 0}, lens.fy < 0 ? -1 : 1);
    for (std::size_t i = 0; i < 3; ++i) {
      put(28 + i, forward[i]);
      put(31 + i, right[i]);
      put(34 + i, down[i]);
    }
  }
  put(37, kLayerMetresPerUnit);
  words[38] = put_area_lights(words.subspan(kLightWords, kAreaLightWords * kMaximumAreaLights), frame.lights, origin);
  put_environment(words.subspan(kEnvironment, kEnvironmentWords), frame);
  if (words[kEnvironment]) {
    // The first two bands in layer space for the sphere (particle_lighting.glsl): band 0's
    // constant and band 1's gradient, turned back from the environment frame (lighting.glsl:
    // layer (x, y, z) is world (x, -y, -z), then rotated about world up).
    const double c = std::cos(frame.environment->rotation), s = std::sin(frame.environment->rotation);
    for (std::size_t channel = 0; channel < 3; ++channel) {
      const auto coefficient = [&](std::size_t i) {
        return double(std::bit_cast<float>(words[kEnvironment + 3 + 3 * i + channel]));
      };
      put(kEnvironmentLinear + channel, 0.282095 * coefficient(0));
      const Vector3 local{0.488603 * coefficient(3), 0.488603 * coefficient(1), 0.488603 * coefficient(2)};
      const Vector3 world{c * local[0] + s * local[2], local[1], -s * local[0] + c * local[2]};
      const Vector3 layer{world[0], -world[1], -world[2]};
      for (std::size_t i = 0; i < 3; ++i) put(kEnvironmentLinear + 3 + 3 * channel + i, layer[i]);
    }
  }
  // One look record per population: Light Response, Roundness, Translucency, spare.
  words[39] = static_cast<std::uint32_t>(table.size());
  const auto looks = std::max<std::size_t>(1, frame.looks.size());
  for (std::size_t population = 0; population < looks; ++population) {
    const auto look = frame.looks.empty() ? core::Particle3DLook{} : frame.looks[population];
    for (double value : {look.light_response, look.roundness, look.translucency, 0.0})
      table.push_back(std::bit_cast<std::uint32_t>(float(value)));
  }
  return block;
}

std::shared_ptr<const std::array<float, 27>> environment_irradiance(const core::Layer3DFrameEnvironment& environment,
                                                                    bool wait, bool& pending) {
  auto& cache = environments();
  std::shared_future<std::shared_ptr<const Irradiance>> result;
  {
    const std::scoped_lock lock(cache.mutex);
    const auto preset = core::environment_preset_index(environment.kind).has_value();
    const auto* identity = preset ? nullptr : environment.image.get();
    const auto found = std::ranges::find_if(cache.entries, [&](const Entry& entry) {
      return entry.kind == environment.kind && entry.image.get() == identity;
    });
    if (found != cache.entries.end()) {
      cache.entries.splice(cache.entries.begin(), cache.entries, found);
    } else {
      // Only a finished decode is dropped: an unfinished future would block here.
      for (auto at = cache.entries.end(); cache.entries.size() >= kEnvironmentCapacity && at != cache.entries.begin();) {
        --at;
        if (at->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) at = cache.entries.erase(at);
      }
      auto image = preset ? nullptr : environment.image;
      cache.entries.push_front({environment.kind, image,
                                std::async(std::launch::async, decode_irradiance, environment.kind, image,
                                           environment.image_name).share()});
    }
    result = cache.entries.front().result;
  }
  if (!wait && result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
    pending = true;
    return nullptr;
  }
  return result.get();
}

std::shared_ptr<const core::Particle3DFrame> with_environment(const std::shared_ptr<const core::Particle3DFrame>& frame,
                                                              bool wait, bool& pending) {
  if (!frame || !frame->environment || frame->environment_irradiance) return frame;
  auto irradiance = environment_irradiance(*frame->environment, wait, pending);
  if (!irradiance) return frame;
  // The draw recognises a repeated request by its frame object, so one frame always resolves to
  // the same copy while both live (draws run on the canvas thread).
  struct Resolved final {
    std::weak_ptr<const core::Particle3DFrame> source;
    std::shared_ptr<const core::Particle3DFrame> frame;
  };
  thread_local std::list<Resolved> resolved;
  std::erase_if(resolved, [](const Resolved& entry) { return entry.source.expired(); });
  for (const auto& entry : resolved)
    if (entry.source.lock() == frame && entry.frame->environment_irradiance == irradiance) return entry.frame;
  auto copy = std::make_shared<core::Particle3DFrame>(*frame);
  copy->environment_irradiance = std::move(irradiance);
  resolved.push_front({frame, copy});
  if (resolved.size() > 64) resolved.pop_back();
  return copy;
}

}  // namespace vecto::renderer::particles3d
