#include "layer_environment.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/color.hpp"

#include <filament/Engine.h>
#include <filament/IndirectLight.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament-iblprefilter/IBLPrefilterContext.h>
#include <math/mat3.h>
#include <math/vec3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace vecto::renderer::gltf {
namespace {
using filament::math::float3;
using Pixels = std::vector<std::array<float, 4>>;
constexpr unsigned width = 1024, height = 512;
constexpr double pi = std::numbers::pi;

float3 vector(solid::Vec3 v) { return {v.x, v.y, v.z}; }
float3 lerp_rgb(float3 a, float3 b, float t) { return a * (1 - t) + b * t; }

float3 sample(const solid::EnvironmentMap& map, double u, double v) {
  const double x = (u - std::floor(u)) * map.width - .5;
  const double y = v * map.height - .5;
  const int ix = int(std::floor(x)), iy = int(std::floor(y));
  const auto texel = [&](int column, int row) {
    column = (column % int(map.width) + int(map.width)) % int(map.width);
    row = std::clamp(row, 0, int(map.height) - 1);
    return vector(map.pixels[std::size_t(row) * map.width + unsigned(column)]);
  };
  return lerp_rgb(lerp_rgb(texel(ix, iy), texel(ix + 1, iy), float(x - ix)),
                  lerp_rgb(texel(ix, iy + 1), texel(ix + 1, iy + 1), float(x - ix)), float(y - iy));
}

filament::Texture::PixelBufferDescriptor upload(Pixels&& pixels) {
  auto owner = std::make_unique<Pixels>(std::move(pixels));
  filament::Texture::PixelBufferDescriptor result(owner->data(), owner->size() * sizeof((*owner)[0]),
      filament::Texture::Format::RGBA, filament::Texture::Type::FLOAT);
  result.setCallback([](void*, std::size_t, void* pointer) { delete static_cast<Pixels*>(pointer); },
                     owner.release());
  return result;
}
}

struct LayerEnvironment::State final {
  filament::Engine& engine;
  filament::Scene& scene;
  IBLPrefilterContext context;
  IBLPrefilterContext::EquirectangularToCubemap converter;
  IBLPrefilterContext::SpecularFilter filter;
  filament::Texture* equirect{};
  filament::Texture* cubemap{};
  filament::Texture* reflections{};
  filament::IndirectLight* light{};
  // What the built maps show, apart from one rotation shared by every environment.
  struct Built final {
    std::shared_ptr<const solid::EnvironmentMap> map;
    float gain{}, rotation{};  // rotation relative to the first environment's
    bool operator==(const Built&) const = default;
  };
  std::vector<Built> built;
  solid::Vec3 built_low{}, built_high{};
  core::RenderingSpace built_space{};
  float built_rotation{};  // the first environment's rotation the maps were built at

  State(filament::Engine& e, filament::Scene& s)
      : engine(e), scene(s), context(e), converter(context),
        filter(context, {.sampleCount = 256, .levelCount = 5}) {}
  ~State() {
    scene.setIndirectLight(nullptr);
    if (light) engine.destroy(light);
    if (reflections) engine.destroy(reflections);
    if (cubemap) engine.destroy(cubemap);
    if (equirect) engine.destroy(equirect);
  }
};

LayerEnvironment::LayerEnvironment(filament::Engine& engine, filament::Scene& scene)
    : state_(std::make_unique<State>(engine, scene)) {}
LayerEnvironment::~LayerEnvironment() = default;

void LayerEnvironment::update(const solid::Scene& input) {
  using filament::Texture;
  auto& s = *state_;
  const float rotation = input.environments.empty() ? 0.f : input.environments.front().rotation;
  std::vector<State::Built> built;
  for (const auto& environment : input.environments)
    built.push_back({environment.map, environment.gain, environment.rotation - rotation});
  const auto same = [](solid::Vec3 a, solid::Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
  if (s.light && built == s.built && same(input.environment_low, s.built_low) &&
      same(input.environment_high, s.built_high) && input.rendering_space == s.built_space) {
    // Only the shared rotation changed: turn the built light about +Y instead of rebuilding it.
    // A positive angle about +Y matches a rebuild at the new rotation (vecto.material.preview).
    s.light->setRotation(filament::math::mat3f::rotation(rotation - s.built_rotation, float3{0, 1, 0}));
    return;
  }
  const auto to709 = color::rgb_transform(color::rendering_rgb_space(input.rendering_space),
                                         color::LinearRgbSpace::rec709);
  // The maps keep relative radiance and the light's intensity carries the gain: Filament's
  // reflection prefilter compresses radiance above 1024 and stores 11- and 16-bit floats, so
  // an exposure-scaled map (gain 38400 in the 3D Preview) loses every highlight brighter than
  // a few percent of white, leaving reflections far darker than the irradiance.
  float intensity = 1;
  for (const auto& environment : input.environments) intensity = std::max(intensity, environment.gain);
  std::array<float3, 9> coefficients{};
  for (const auto& environment : input.environments) {
    if (!environment.map) continue;
    const auto& map = *environment.map;
    const double dphi = 2 * pi / map.width, dtheta = pi / map.height;
    for (unsigned y = 0; y < map.height; ++y) {
      const double theta = (y + .5) * dtheta;
      for (unsigned x = 0; x < map.width; ++x) {
        const double phi = (x + .5) * dphi - pi - environment.rotation;
        const float dx = float(std::sin(theta) * std::cos(phi));
        const float dy = float(std::cos(theta)), dz = float(std::sin(theta) * std::sin(phi));
        const std::array<float, 9> basis{.282095f, -.488603f * dy, .488603f * dz, -.488603f * dx,
            1.092548f * dx * dy, -1.092548f * dy * dz, .315392f * (3 * dz * dz - 1),
            -1.092548f * dx * dz, .546274f * (dx * dx - dy * dy)};
        const auto rgb = vector(solid::convert_rgb(map.pixels[std::size_t(y) * map.width + x], to709)) *
                         float(environment.gain / intensity * std::sin(theta) * dphi * dtheta);
        for (unsigned i = 0; i < coefficients.size(); ++i) coefficients[i] += rgb * basis[i];
      }
    }
  }

  Pixels pixels(std::size_t(width) * height);
  for (unsigned y = 0; y < height; ++y) {
    const double v = (y + .5) / height;
    const auto sky = lerp_rgb(vector(input.environment_low), vector(input.environment_high),
                              float(std::cos(pi * v) * .5 + .5));
    for (unsigned x = 0; x < width; ++x) {
      const double u = (x + .5) / width;
      auto radiance = input.environments.empty() ? sky : float3{};
      for (const auto& environment : input.environments) {
        // Filament's mirrored converter measures longitude from +Z; the scene
        // measures it from +X. The quarter turn also keeps authored +Y rotation
        // identical to the path tracer. Background visibility does not mask light.
        radiance += environment.gain / intensity * (environment.map
            ? sample(*environment.map, u + .25 + environment.rotation / (2 * pi), v) : sky);
      }
      const auto rgb = solid::convert_rgb({radiance.x, radiance.y, radiance.z}, to709);
      pixels[std::size_t(y) * width + x] = {rgb.x, rgb.y, rgb.z, 1};
    }
  }
  if (!s.equirect) {
    s.equirect = Texture::Builder().width(width).height(height).levels(0xff)
        .usage(Texture::Usage::UPLOADABLE | Texture::Usage::SAMPLEABLE | Texture::Usage::GEN_MIPMAPPABLE)
        .sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA16F).build(s.engine);
    if (!s.equirect) throw std::runtime_error("Cannot allocate Filament environment reflection texture");
  }
  s.equirect->setImage(s.engine, 0, upload(std::move(pixels)));
  s.cubemap = s.converter(s.equirect, s.cubemap);
  if (!s.cubemap) throw std::runtime_error("Cannot convert Filament environment reflections");
  s.reflections = s.filter(s.cubemap, s.reflections);
  if (!s.reflections) throw std::runtime_error("Cannot filter Filament environment reflections");

  auto* next = filament::IndirectLight::Builder().radiance(3, coefficients.data())
      .reflections(s.reflections).intensity(intensity).build(s.engine);
  if (!next) throw std::runtime_error("Cannot create Filament environment lighting");
  s.scene.setIndirectLight(next);
  if (s.light) s.engine.destroy(s.light);
  s.light = next;
  s.built = std::move(built);
  s.built_low = input.environment_low;
  s.built_high = input.environment_high;
  s.built_space = input.rendering_space;
  s.built_rotation = rotation;
}
}
