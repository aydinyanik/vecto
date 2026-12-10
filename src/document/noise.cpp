#include "vecto/core/noise.hpp"

#include <array>
#include <algorithm>
#include <cmath>

namespace vecto::core {
#include "noise_blue_asset.inc"
AffineTransform scalar_noise_mapping_transform(ScalarNoiseMapping mapping,Rect bounds,
                                               AffineTransform world) noexcept {
  if(mapping==ScalarNoiseMapping::object_bounds) {
    const double w=bounds.width!=0?bounds.width:1,h=bounds.height!=0?bounds.height:1;
    return {1/w,0,0,-1/h,-bounds.x/w,(bounds.y+bounds.height)/h};
  }
  if(mapping==ScalarNoiseMapping::object_space)world={};
  constexpr double unit=1/kScalarNoiseObjectUnit;
  return {world.a*unit,-world.b*unit,world.c*unit,-world.d*unit,world.tx*unit,-world.ty*unit};
}
namespace {

bool finite(double value) noexcept { return std::isfinite(value); }
bool finite(Point value) noexcept { return finite(value.x) && finite(value.y); }

bool valid_remap(const std::vector<SplineProfilePoint>& profile) noexcept {
  if (profile.size() < 2 || profile.size() > 64) return false;
  double previous = -1.0;
  for (std::size_t index = 0; index < profile.size(); ++index) {
    const auto& point = profile[index];
    if (point.id.text().empty() || !finite(point.position) || !finite(point.value) ||
        !finite(point.in_handle) || !finite(point.out_handle) ||
        point.position < 0.0 || point.position > 1.0 || point.position <= previous ||
        std::abs(point.value) > 1.0 || point.position + point.in_handle.x < 0.0 ||
        point.position + point.in_handle.x > 1.0 || point.position + point.out_handle.x < 0.0 ||
        point.position + point.out_handle.x > 1.0 || std::abs(point.in_handle.y) > 2.0 ||
        std::abs(point.out_handle.y) > 2.0 ||
        std::abs(point.value + point.in_handle.y) > 1.0 ||
        std::abs(point.value + point.out_handle.y) > 1.0) return false;
    previous = point.position;
  }
  return profile.front().position == 0.0 && profile.back().position == 1.0;
}

}  // namespace

bool valid_scalar_noise_settings(const ScalarNoiseSettings& value) noexcept {
  bool valid=true;
#define NOISE_FIELD(MEMBER,LOW,HIGH) valid = valid && finite(double(value.MEMBER)) && double(value.MEMBER)>=LOW && double(value.MEMBER)<=HIGH;
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  if (!valid) return false;
  return static_cast<unsigned>(value.family) <=
          static_cast<unsigned>(ScalarNoiseFamily::wave) &&
      static_cast<unsigned>(value.cellular_output) <=
          static_cast<unsigned>(ScalarNoiseCellularOutput::n_sphere_radius) &&
      static_cast<unsigned>(value.cellular_metric) <=
          static_cast<unsigned>(ScalarNoiseCellularMetric::minkowski) &&
      finite(value.w) && std::abs(value.w) <= 1'000'000 &&
      finite(value.speed) && std::abs(value.speed) <= 1'000'000 &&
      finite(value.frequency) && value.frequency >= 0.01 && value.frequency <= kScalarNoiseMaxFrequency &&
      finite(value.offset_x) && std::abs(value.offset_x) <= 1'000'000 &&
      finite(value.offset_y) && std::abs(value.offset_y) <= 1'000'000 &&
      value.octaves >= 1 && value.octaves <= 8 && finite(value.roughness) &&
      value.roughness >= 0.0 && value.roughness <= 1.0 && finite(value.contrast) &&
      value.contrast >= 0.0 && value.contrast <= 4.0 &&
      finite(value.minkowski_exponent) && value.minkowski_exponent >= 1.0 &&
      value.minkowski_exponent <= 8.0 && finite(value.cellular_smoothness) &&
      value.cellular_smoothness >= 0.0 && value.cellular_smoothness <= 1.0 &&
      finite(value.gabor_bandwidth) && value.gabor_bandwidth >= 0.1 &&
      value.gabor_bandwidth <= 1.0 && finite(value.gabor_frequency) &&
      value.gabor_frequency >= 0.0 && value.gabor_frequency <= 16.0 &&
      finite(value.gabor_anisotropy) && value.gabor_anisotropy >= 1.0 &&
      value.gabor_anisotropy <= 8.0 && finite(value.gabor_angle) &&
      std::abs(value.gabor_angle) <= 1'000'000.0 &&
      (value.cellular_output != ScalarNoiseCellularOutput::distance_to_edge ||
       value.cellular_metric == ScalarNoiseCellularMetric::euclidean) &&
      (value.remap.empty() || valid_remap(value.remap));
}

std::array<double, 4> scalar_noise_shape(const ScalarNoiseDomain& domain) noexcept {
  // Remainder first keeps large keyed turns exact.
  const double radians = std::remainder(domain.rotation, 360.0) * (3.14159265358979323846 / 180.0);
  const double c = std::cos(radians), s = std::sin(radians);
  // Turn the Y-up domain by +angle (the pattern turns clockwise on the canvas), then
  // divide by the stretch along the turned axes.
  const double x = 100.0 / domain.scale_x, y = 100.0 / domain.scale_y;
  return {c * x, s * y, -s * x, c * y};
}

Point scalar_noise_lattice_point(const ScalarNoiseDomain& domain, Point mapped) noexcept {
  const auto m = scalar_noise_shape(domain);
  return {(m[0] * mapped.x + m[2] * mapped.y) * domain.frequency - domain.offset_x,
          (m[1] * mapped.x + m[3] * mapped.y) * domain.frequency - domain.offset_y};
}

std::vector<SplineProfilePoint> default_noise_remap() {
  return {{make_uuid_v7(), 0.0, -1.0, {}, {1.0 / 3.0, 2.0 / 3.0}},
          {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -2.0 / 3.0}, {}}};
}

std::string_view scalar_noise_family_name(ScalarNoiseFamily value) noexcept {
  static constexpr std::array names{"smooth-fbm", "perlin", "simplex", "gabor",
      "turbulence", "ridged", "curl-flow", "cellular", "phasor", "white", "box", "sparse", "ripple",
      "scratches", "paper", "stone", "wave"};
  return names[static_cast<std::size_t>(value)];
}

std::optional<ScalarNoiseFamily> parse_scalar_noise_family(std::string_view value) noexcept {
  for (std::size_t index = 0; index < 17; ++index)
    if (scalar_noise_family_name(static_cast<ScalarNoiseFamily>(index)) == value)
      return static_cast<ScalarNoiseFamily>(index);
  return std::nullopt;
}

std::string_view scalar_noise_mapping_name(ScalarNoiseMapping value) noexcept {
  static constexpr std::array names{"object-space", "canvas", "object-bounds"};
  return names[static_cast<std::size_t>(value)];
}
std::optional<ScalarNoiseMapping> parse_scalar_noise_mapping(std::string_view value) noexcept {
  for (unsigned i=0;i<3;++i)
    if (scalar_noise_mapping_name(static_cast<ScalarNoiseMapping>(i))==value)
      return static_cast<ScalarNoiseMapping>(i);
  return std::nullopt;
}

std::string_view scalar_noise_cellular_output_name(
    ScalarNoiseCellularOutput value) noexcept {
  static constexpr std::array names{"f1", "f2", "f2-f1", "smooth-f1",
      "cell-value", "distance-to-edge", "n-sphere-radius"};
  return names[static_cast<std::size_t>(value)];
}

std::optional<ScalarNoiseCellularOutput> parse_scalar_noise_cellular_output(
    std::string_view value) noexcept {
  for (std::size_t index = 0; index < 7; ++index)
    if (scalar_noise_cellular_output_name(
            static_cast<ScalarNoiseCellularOutput>(index)) == value)
      return static_cast<ScalarNoiseCellularOutput>(index);
  return std::nullopt;
}

std::string_view scalar_noise_cellular_metric_name(
    ScalarNoiseCellularMetric value) noexcept {
  static constexpr std::array names{"euclidean", "manhattan", "chebyshev", "minkowski"};
  return names[static_cast<std::size_t>(value)];
}

std::optional<ScalarNoiseCellularMetric> parse_scalar_noise_cellular_metric(
    std::string_view value) noexcept {
  for (std::size_t index = 0; index < 4; ++index)
    if (scalar_noise_cellular_metric_name(
            static_cast<ScalarNoiseCellularMetric>(index)) == value)
      return static_cast<ScalarNoiseCellularMetric>(index);
  return std::nullopt;
}

}  // namespace vecto::core
