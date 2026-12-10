// The light binding of 3D Layer bodies drawn by the particle renderer (gaussian-splats.md
// section 6): the Area Lights that light the 3D Layer a body belongs to, as the path tracer
// and the raster preview see them (an enabled, visible light inside that layer), and the
// Shadow Catchers its Gaussian Splat shadows reach (section 7) and the captures casting into
// its one shadow grid (GS-007).
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/catcher_outline.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/plane_intent.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace vecto::core {
namespace {

// The nearest ancestor of `node` (itself included) that is a 3D Layer.
std::optional<Uuid> enclosing_layer(const Document& document, const Uuid& node) {
  for (std::optional<Uuid> at{node}; at; at = document.parent_of(*at)) {
    if (document.layers_3d.find(*at)) return at;
  }
  return std::nullopt;
}

}  // namespace

std::optional<Uuid> layer_3d_enclosing(const Document& document, const Uuid& member) {
  return enclosing_layer(document, member);
}

std::optional<Layer3DFrameEnvironment> layer_3d_frame_environment(const Document& document, const Uuid& member) {
  const auto layer = enclosing_layer(document, member);
  if (!layer) return std::nullopt;
  const auto* settings = document.layers_3d.find(*layer);
  if (!settings || settings->environment == EnvironmentSource::none) return std::nullopt;
  Layer3DFrameEnvironment environment;
  environment.kind = settings->environment;
  if (settings->environment == EnvironmentSource::image) {
    // As the path tracer gathers it (solid_frame_gather.cpp): the Image's file bytes.
    const auto* image = settings->environment_image ? document.raster.find_image(*settings->environment_image) : nullptr;
    if (!image || !image->original) return std::nullopt;
    environment.image = image->original;
    environment.image_name = image->name;
  }
  environment.gain = std::exp2(settings->environment_exposure);
  environment.rotation = settings->environment_rotation * std::numbers::pi / 180;
  return environment;
}

std::uint32_t layer_3d_frame_shadow_columns(const Document& document, const Uuid& member) {
  const auto layer = enclosing_layer(document, member);
  const auto* settings = layer ? document.layers_3d.find(*layer) : nullptr;
  return settings ? layer_3d_shadow_columns(settings->shadow_quality) : 0U;
}

std::vector<Layer3DFrameLight> layer_3d_frame_lights(const Document& document, const Uuid& member) {
  std::vector<Layer3DFrameLight> lights;
  const auto layer = enclosing_layer(document, member);
  if (!layer) return lights;
  for (const auto& light : document.area_lights.area_lights()) {
    if (enclosing_layer(document, light.owner) != layer || !catcher_active(document, light.owner)) continue;
    const auto world = spatial_world(document, light.owner);
    if (!world || !valid_area_light(light)) continue;
    const auto colour = color_in_space(light.color, ColorSpace::linear_srgb);
    const double power = light.power * std::clamp(light.color.alpha, 0.0, 1.0);
    lights.push_back({light.owner, *world, light.width, light.height, light.spread,
                      {power * std::max(colour.red, 0.0), power * std::max(colour.green, 0.0),
                       power * std::max(colour.blue, 0.0)}});
  }
  return lights;
}

std::vector<Layer3DFrameCatcher> layer_3d_frame_catchers(const Document& document, const Uuid& member) {
  std::vector<Layer3DFrameCatcher> catchers;
  const auto layer = enclosing_layer(document, member);
  if (!layer) return catchers;
  for (const auto& plane : document.planes.planes()) {
    if (enclosing_layer(document, plane.owner) != layer || !catcher_active(document, plane.owner)) continue;
    const auto world = spatial_world(document, plane.owner);
    if (!world || !(plane.width > 0) || !(plane.height > 0)) continue;
    catchers.push_back({plane.owner, *world, plane.width, plane.height, std::clamp(plane.opacity, 0.0, 1.0)});
  }
  return catchers;
}

std::vector<Uuid> layer_3d_light_owners(const Document& document, const Uuid& member) {
  std::vector<Uuid> owners;
  const auto layer = enclosing_layer(document, member);
  if (!layer) return owners;
  for (const auto& light : document.area_lights.area_lights()) {
    if (enclosing_layer(document, light.owner) == layer) owners.push_back(light.owner);
  }
  for (const auto& plane : document.planes.planes()) {
    if (enclosing_layer(document, plane.owner) == layer) owners.push_back(plane.owner);
  }
  return owners;
}

std::vector<Uuid> layer_3d_splat_casters(const Document& document, const Uuid& member) {
  std::vector<Uuid> casters;
  const auto layer = enclosing_layer(document, member);
  if (!layer) return casters;
  for (const auto& image : document.raster.images()) {
    if (!image.splat || !image.splat_source || !(image.splat->light_response > 0) || !image.splat->cast_shadows) continue;
    if (enclosing_layer(document, image.id) != layer || !catcher_active(document, image.id)) continue;
    casters.push_back(image.id);
  }
  return casters;
}

std::vector<Uuid> layer_3d_splat_owners(const Document& document, const Uuid& member) {
  std::vector<Uuid> owners;
  const auto layer = enclosing_layer(document, member);
  if (!layer) return owners;
  for (const auto& image : document.raster.images()) {
    if (image.splat && image.id != member && enclosing_layer(document, image.id) == layer) owners.push_back(image.id);
  }
  return owners;
}

}  // namespace vecto::core
