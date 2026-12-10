#include "spectral_refraction_handles.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
namespace {
double bounded(std::string_view field, double value) {
  for (const auto& property : core::spectral_light_properties())
    if (property.field == field) return std::clamp(value, property.minimum, property.maximum);
  return value;
}
}
SpectralRefractionHandleLayout spectral_refraction_handles(const core::SpectralLight& light,
    core::AffineTransform matrix, double view_scale) {
  const double angle = light.direction * std::numbers::pi / 180.;
  const core::Point direction{std::cos(angle), std::sin(angle)}, normal{-direction.y, direction.x};
  const auto origin = core::transform_point(matrix, {light.x, light.y});
  const auto unit = core::transform_point(matrix, {light.x + direction.x, light.y + direction.y});
  const double arrow = 64. / std::max(1.e-9, std::hypot(unit.x-origin.x, unit.y-origin.y) * view_scale);
  const auto normal_unit = core::transform_point(matrix, {light.x + normal.x, light.y + normal.y});
  // Keep the narrow-aperture handle accessible; dragging uses a delta, not this visual offset.
  const double aperture = light.width * .5 +
      28. / std::max(1.e-9, std::hypot(normal_unit.x-origin.x, normal_unit.y-origin.y) * view_scale);
  return {{origin, core::transform_point(matrix, {light.x + direction.x * arrow, light.y + direction.y * arrow}),
      core::transform_point(matrix, {light.x + normal.x * aperture, light.y + normal.y * aperture})}};
}
std::vector<std::string> spectral_handle_properties(const core::Uuid& light, TransformHandle handle) {
  if (handle == TransformHandle::spectral_position) return {core::spectral_light_field(light, "x"), core::spectral_light_field(light, "y")};
  if (handle == TransformHandle::spectral_direction) return {core::spectral_light_field(light, "direction")};
  if (handle == TransformHandle::spectral_width) return {core::spectral_light_field(light, "width")};
  return {};
}
core::SpectralLightPatch spectral_handle_reset(const core::Uuid& effect, const core::Uuid& light, TransformHandle handle) {
  core::SpectralLightPatch patch{.source_effect = effect, .light = light};
  const core::SpectralLight defaults;
  if (handle == TransformHandle::spectral_position) { patch.x = defaults.x; patch.y = defaults.y; }
  else if (handle == TransformHandle::spectral_direction) patch.direction = defaults.direction;
  else if (handle == TransformHandle::spectral_width) patch.width = defaults.width;
  return patch;
}
core::SpectralLightPatch spectral_handle_patch(const core::Uuid& effect, const core::SpectralLight& start,
    const core::SpectralLight& current, TransformHandle handle, core::Point delta, double angle_delta) {
  core::SpectralLightPatch patch{.source_effect = effect, .light = start.id};
  if (handle == TransformHandle::spectral_position) {
    const double x = bounded("x", start.x + delta.x);
    const double y = bounded("y", start.y + delta.y);
    if (std::abs(x-current.x) > 1.e-9) patch.x = x;
    if (std::abs(y-current.y) > 1.e-9) patch.y = y;
  } else if (handle == TransformHandle::spectral_direction) {
    const double angle = bounded("direction", start.direction + angle_delta);
    if (std::abs(angle-current.direction) > 1.e-9) patch.direction = angle;
  } else if (handle == TransformHandle::spectral_width) {
    const double angle = start.direction * std::numbers::pi / 180.;
    const double width = bounded("width", start.width + 2 * (-std::sin(angle)*delta.x + std::cos(angle)*delta.y));
    if (std::abs(width-current.width) > 1.e-9) patch.width = width;
  }
  return patch;
}
}
