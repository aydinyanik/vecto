#include "vecto/core/material.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/gradient_color.hpp"

#include "scalar_noise_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace vecto::core {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSqrtTwo = 1.41421356237309504880;
constexpr double kTwoNegative32 = 0.00000000023283064365386962890625;
constexpr double kDiagonal = 0.70710678118654752440;
constexpr double kU32Range = 4294967296.0;

std::uint32_t lattice_u32(double integer) noexcept {
  double value = std::fmod(integer, kU32Range);
  if (value < 0.0) value += kU32Range;
  return static_cast<std::uint32_t>(value);
}

std::uint32_t hash_lattice(std::uint32_t seed, std::uint32_t ix,
                           std::uint32_t jy, std::uint32_t salt) noexcept {
  std::uint32_t hash = seed ^ (ix * UINT32_C(0x9E3779B1)) ^
      (jy * UINT32_C(0x85EBCA77)) ^ salt;
  hash ^= hash >> 16U;
  hash *= UINT32_C(0x7FEB352D);
  hash ^= hash >> 15U;
  hash *= UINT32_C(0x846CA68B);
  hash ^= hash >> 16U;
  return hash;
}

double fade(double value) noexcept {
  const double squared = value * value;
  const double cubed = squared * value;
  return cubed * (value * (value * 6.0 - 15.0) + 10.0);
}

double lerp(double first, double last, double amount) noexcept {
  return first + amount * (last - first);
}

double perlin_octave(std::uint32_t seed, Point point) noexcept {
  const double floor_x = std::floor(point.x);
  const double floor_y = std::floor(point.y);
  const double fx = point.x - floor_x;
  const double fy = point.y - floor_y;
  const std::uint32_t ix = lattice_u32(floor_x);
  const std::uint32_t iy = lattice_u32(floor_y);
  constexpr std::array<Point, 8> gradients{{
      {1.0, 0.0}, {-1.0, 0.0}, {0.0, 1.0}, {0.0, -1.0},
      {kDiagonal, kDiagonal}, {-kDiagonal, kDiagonal},
      {kDiagonal, -kDiagonal}, {-kDiagonal, -kDiagonal}}};
  const auto dot = [&](std::uint32_t x, std::uint32_t y, double dx, double dy) {
    const auto gradient = gradients[hash_lattice(seed, x, y, 0U) & 7U];
    return gradient.x * dx + gradient.y * dy;
  };
  const double bottom = lerp(dot(ix, iy, fx, fy),
                             dot(ix + 1U, iy, fx - 1.0, fy), fade(fx));
  const double top = lerp(dot(ix, iy + 1U, fx, fy - 1.0),
                          dot(ix + 1U, iy + 1U, fx - 1.0, fy - 1.0), fade(fx));
  return std::clamp(kSqrtTwo * lerp(bottom, top, fade(fy)), -1.0, 1.0);
}

double perlin_fbm(const FillMaterialIntent& material, Point q) noexcept {
  double sum = 0.0;
  double amplitudes = 0.0;
  double frequency = material.scale;
  double amplitude = 1.0;
  for (std::uint8_t octave = 0; octave < material.octaves; ++octave) {
    sum += amplitude * perlin_octave(material.seed + octave,
                                     {q.x * frequency, q.y * frequency});
    amplitudes += amplitude;
    frequency *= material.lacunarity;
    amplitude *= material.gain;
  }
  return 0.5 + 0.5 * std::clamp(sum / amplitudes, -1.0, 1.0);
}

double worley_f1(const FillMaterialIntent& material, Point q) noexcept {
  const double x = q.x * material.scale;
  const double y = q.y * material.scale;
  const double floor_x = std::floor(x);
  const double floor_y = std::floor(y);
  const double fx = x - floor_x;
  const double fy = y - floor_y;
  const std::uint32_t ix = lattice_u32(floor_x);
  const std::uint32_t iy = lattice_u32(floor_y);
  double minimum = std::numeric_limits<double>::infinity();
  int chosen_x = 0;
  int chosen_y = 0;
  for (int cell_y = -2; cell_y <= 2; ++cell_y) {
    for (int cell_x = -2; cell_x <= 2; ++cell_x) {
      const auto cx = ix + static_cast<std::uint32_t>(cell_x);
      const auto cy = iy + static_cast<std::uint32_t>(cell_y);
      const double offset_x =
          (static_cast<double>(hash_lattice(material.seed, cx, cy,
                                            UINT32_C(0xA511E9B3))) + 0.5) * kTwoNegative32;
      const double offset_y =
          (static_cast<double>(hash_lattice(material.seed, cx, cy,
                                            UINT32_C(0x63D83595))) + 0.5) * kTwoNegative32;
      const double dx = static_cast<double>(cell_x) + offset_x - fx;
      const double dy = static_cast<double>(cell_y) + offset_y - fy;
      const double squared = dx * dx + dy * dy;
      if (squared < minimum ||
          (squared == minimum && (cell_y < chosen_y ||
                                  (cell_y == chosen_y && cell_x < chosen_x)))) {
        minimum = squared;
        chosen_x = cell_x;
        chosen_y = cell_y;
      }
    }
  }
  return std::clamp(std::sqrt(minimum) / kSqrtTwo, 0.0, 1.0);
}

LinearRgba linear_color(Color color) noexcept {
  color = color_in_space(color, ColorSpace::linear_srgb);
  return {color.red * color.alpha, color.green * color.alpha,
          color.blue * color.alpha, color.alpha};
}

LinearRgba freeform_sample(const FillMaterialIntent& material, Point uv) noexcept {
  const auto& points = material.freeform_points;
  if (points.size() > 16U) return {};
  const auto coordinates = freeform_gradient_coordinates(material);
  const bool polar = material.interpolation == BlendColorSpace::oklch || material.interpolation == BlendColorSpace::lch;
  const double neutral = material.interpolation == BlendColorSpace::oklch ? 1e-6 : 1e-4;
  const FreeformGradientPoint* coincident{};
  std::array<double, 4> sum{};
  double total{}, hue_weight{};
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto& point = points[i];
    if (point.uv == uv && (!coincident || point.id.text() < coincident->id.text()))
      coincident = &point;
    const double dx = uv.x - point.uv.x, dy = uv.y - point.uv.y;
    const double weight = 1.0 / (dx * dx + dy * dy + 1.0e-12);
    const auto& value = coordinates[i];
    const double contribution = weight * value[3];
    sum[0] += contribution * value[0]; sum[1] += contribution * value[1];
    if (!polar || value[1] >= neutral) {
      sum[2] += contribution * value[2]; hue_weight += contribution;
    }
    sum[3] += contribution;
    total += weight;
  }
  if (coincident) {
    auto color = coincident->color;
    color.alpha *= coincident->opacity;
    return linear_color(color);
  }
  if (total == 0.0 || sum[3] == 0.0) return {};
  sum[0] /= sum[3]; sum[1] /= sum[3];
  sum[2] = polar ? (hue_weight > 0.0 ? sum[2] / hue_weight : 0.0) : sum[2] / sum[3];
  sum[3] /= total;
  return linear_color(blend_color_from_coordinates(sum, material.interpolation));
}

LinearRgba ramp_sample(const std::vector<GradientStop>& stops, double coordinate,
                       BlendColorSpace space = BlendColorSpace::oklch, bool longest_hue_route = false) {
  if (stops.empty()) return {};
  const double t = std::clamp(coordinate, 0.0, 1.0);
  const auto before = [](const GradientStop& left, const GradientStop& right) {
    if (left.offset != right.offset) return left.offset < right.offset;
    return left.id.text() < right.id.text();
  };
  // The same neighbours as stable ordering by (offset, id), without allocation.
  // Equal keys keep the last lower stop and the first upper stop in input order.
  const GradientStop* lower_stop = nullptr;
  const GradientStop* upper_stop = nullptr;
  for (const auto& stop : stops) {
    if (t < stop.offset) {
      if (!upper_stop || before(stop, *upper_stop)) upper_stop = &stop;
    } else {
      if (!lower_stop || !before(stop, *lower_stop)) lower_stop = &stop;
    }
  }
  if (!lower_stop) return linear_color(upper_stop->color);
  if (!upper_stop) return linear_color(lower_stop->color);
  const double span = upper_stop->offset - lower_stop->offset;
  if (span <= 0.0) return linear_color(upper_stop->color);
  const double amount = gradient_stop_blend(*upper_stop, (t - lower_stop->offset) / span);
  return linear_color(interpolate_gradient_color(lower_stop->color, upper_stop->color, amount, space, longest_hue_route));
}

bool finite_affine(const AffineTransform& value) noexcept {
  return std::isfinite(value.a) && std::isfinite(value.b) &&
      std::isfinite(value.c) && std::isfinite(value.d) &&
      std::isfinite(value.tx) && std::isfinite(value.ty);
}

}  // namespace

std::array<std::array<double, 4>, 16> freeform_gradient_coordinates(const FillMaterialIntent& material) noexcept {
  std::array<std::array<double, 4>, 16> result{};
  std::array<double, 16> hues{};
  std::size_t hue_count{};
  const bool polar = material.interpolation == BlendColorSpace::oklch || material.interpolation == BlendColorSpace::lch;
  const double neutral = material.interpolation == BlendColorSpace::oklch ? 1e-6 : 1e-4;
  for (std::size_t i = 0; i < std::min(result.size(), material.freeform_points.size()); ++i) {
    const auto& point = material.freeform_points[i];
    auto color = point.color; color.alpha *= point.opacity;
    auto& value = result[i]; value = blend_color_coordinates(color, material.interpolation);
    if (polar && value[1] >= neutral && value[3] > 0.0) {
      value[2] = wrap_color_hue(value[2]); hues[hue_count++] = value[2];
    }
  }
  if (!polar || hue_count == 0U) return result;
  std::sort(hues.begin(), hues.begin() + static_cast<std::ptrdiff_t>(hue_count));
  // One fill-wide branch cut keeps the spatial field continuous. Choose the
  // largest empty interval for the short route, smallest for the long route.
  double start = hues[0], selected_gap = hues[0] + 360.0 - hues[hue_count - 1U];
  for (std::size_t i = 1; i < hue_count; ++i) {
    const double gap = hues[i] - hues[i - 1U];
    const bool better = material.longest_hue_route
        ? gap > 1e-10 && gap < selected_gap - 1e-10 : gap > selected_gap + 1e-10;
    if (better) { selected_gap = gap; start = hues[i]; }
  }
  for (auto& value : result)
    if (value[1] >= neutral && value[3] > 0.0 && value[2] < start) value[2] += 360.0;
  return result;
}

std::string_view fill_material_type_name(FillMaterialType value) noexcept {
  switch (value) {
    case FillMaterialType::solid: return "solid";
    case FillMaterialType::linear_gradient: return "linear_gradient";
    case FillMaterialType::radial_gradient: return "radial_gradient";
    case FillMaterialType::conic_gradient: return "conic_gradient";
    case FillMaterialType::diamond_gradient: return "diamond_gradient";
    case FillMaterialType::noise: return "noise";
    case FillMaterialType::perlin_fbm: return "perlin_fbm";
    case FillMaterialType::worley: return "worley";
    case FillMaterialType::sdf_gradient: return "sdf_gradient";
    case FillMaterialType::index_gradient: return "index_gradient";
    case FillMaterialType::freeform_gradient: return "freeform_gradient";
    case FillMaterialType::pattern: return "pattern";
    case FillMaterialType::data_gradient: return "data_gradient";
    case FillMaterialType::curvature: return "curvature";
    case FillMaterialType::thickness: return "thickness";
    case FillMaterialType::unknown: return "unknown";
  }
  return "unknown";
}

FillMaterialType parse_fill_material_type(std::string_view value) noexcept {
  if (value == "solid") return FillMaterialType::solid;
  if (value == "linear_gradient") return FillMaterialType::linear_gradient;
  if (value == "radial_gradient") return FillMaterialType::radial_gradient;
  if (value == "conic_gradient") return FillMaterialType::conic_gradient;
  if (value == "diamond_gradient") return FillMaterialType::diamond_gradient;
  if (value == "noise") return FillMaterialType::noise;
  if (value == "perlin_fbm") return FillMaterialType::perlin_fbm;
  if (value == "worley") return FillMaterialType::worley;
  if (value == "sdf_gradient") return FillMaterialType::sdf_gradient;
  if (value == "index_gradient") return FillMaterialType::index_gradient;
  if (value == "freeform_gradient") return FillMaterialType::freeform_gradient;
  if (value == "pattern") return FillMaterialType::pattern;
  if (value == "data_gradient") return FillMaterialType::data_gradient;
  if (value == "curvature") return FillMaterialType::curvature;
  if (value == "thickness") return FillMaterialType::thickness;
  return FillMaterialType::unknown;
}

std::string_view mapping_space_name(MappingSpace value) noexcept {
  return value == MappingSpace::world ? "world" : "object_bounds";
}

std::optional<MappingSpace> parse_mapping_space(std::string_view value) noexcept {
  if (value == "object_bounds") return MappingSpace::object_bounds;
  if (value == "world") return MappingSpace::world;
  return std::nullopt;
}

std::string_view gradient_stop_interpolation_name(GradientStopInterpolation value) noexcept {
  switch (value) {
    case GradientStopInterpolation::linear: return "linear";
    case GradientStopInterpolation::smooth: return "smooth";
    case GradientStopInterpolation::ease_in: return "ease_in";
    case GradientStopInterpolation::ease_out: return "ease_out";
    case GradientStopInterpolation::sharp: return "sharp";
  }
  return "linear";
}

std::optional<GradientStopInterpolation> parse_gradient_stop_interpolation(std::string_view value) noexcept {
  if (value == "linear") return GradientStopInterpolation::linear;
  if (value == "smooth") return GradientStopInterpolation::smooth;
  if (value == "ease_in") return GradientStopInterpolation::ease_in;
  if (value == "ease_out") return GradientStopInterpolation::ease_out;
  if (value == "sharp") return GradientStopInterpolation::sharp;
  return std::nullopt;
}

std::string_view gradient_extend_mode_name(GradientExtendMode value) noexcept {
  switch (value) {
    case GradientExtendMode::pad: return "pad";
    case GradientExtendMode::repeat: return "repeat";
    case GradientExtendMode::reflect: return "reflect";
  }
  return "pad";
}

std::optional<GradientExtendMode> parse_gradient_extend_mode(
    std::string_view value) noexcept {
  if (value == "pad") return GradientExtendMode::pad;
  if (value == "repeat") return GradientExtendMode::repeat;
  if (value == "reflect") return GradientExtendMode::reflect;
  return std::nullopt;
}

std::string_view sdf_pivot_mode_name(SdfPivotMode value) noexcept {
  return value == SdfPivotMode::fill_center ? "fill_center" : "source_center";
}

std::optional<SdfPivotMode> parse_sdf_pivot_mode(std::string_view value) noexcept {
  if (value == "source_center") return SdfPivotMode::source_center;
  if (value == "fill_center") return SdfPivotMode::fill_center;
  return std::nullopt;
}

std::string_view pattern_paint_mapping_name(PatternPaintMapping value) noexcept {
  return value == PatternPaintMapping::canvas ? "canvas" : "object";
}

std::optional<PatternPaintMapping> parse_pattern_paint_mapping(std::string_view value) noexcept {
  if (value == "object") return PatternPaintMapping::object;
  if (value == "canvas") return PatternPaintMapping::canvas;
  return std::nullopt;
}

namespace {
constexpr std::array<std::string_view, kDataGradientChannelCount> kDataGradientChannels{
    "speed", "vorticity", "age", "depth", "foam"};
}
std::string_view data_gradient_channel_name(DataGradientChannel value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kDataGradientChannels.size() ? kDataGradientChannels[index] : std::string_view{};
}

std::optional<DataGradientChannel> parse_data_gradient_channel(std::string_view value) noexcept {
  const auto found = std::ranges::find(kDataGradientChannels, value);
  if (found == kDataGradientChannels.end()) return std::nullopt;
  return static_cast<DataGradientChannel>(found - kDataGradientChannels.begin());
}

std::string_view sdf_scale_mode_name(SdfScaleMode value) noexcept {
  return value == SdfScaleMode::anisotropic ? "anisotropic" : "euclidean";
}

std::optional<SdfScaleMode> parse_sdf_scale_mode(std::string_view value) noexcept {
  if (value == "euclidean") return SdfScaleMode::euclidean;
  if (value == "anisotropic") return SdfScaleMode::anisotropic;
  return std::nullopt;
}

double apply_gradient_extend(double coordinate, GradientExtendMode mode) noexcept {
  if (!std::isfinite(coordinate)) return 0.0;
  if (mode == GradientExtendMode::pad) return std::clamp(coordinate, 0.0, 1.0);
  if (mode == GradientExtendMode::repeat)
    return coordinate - std::floor(coordinate);
  double repeated = coordinate - std::floor(coordinate / 2.0) * 2.0;
  if (repeated < 0.0) repeated += 2.0;
  return repeated <= 1.0 ? repeated : 2.0 - repeated;
}

std::string_view index_gradient_spacing_name(IndexGradientSpacing value) noexcept {
  return value == IndexGradientSpacing::loop ? "loop" : "ends";
}

std::optional<IndexGradientSpacing> parse_index_gradient_spacing(std::string_view value) noexcept {
  if (value == "ends") return IndexGradientSpacing::ends;
  if (value == "loop") return IndexGradientSpacing::loop;
  return std::nullopt;
}

bool GradientRampWindow::identity() const noexcept {
  // Two whole turns are identity for every Spread (Reflect mirrors odd ones).
  return offset - 2.0 * std::floor(offset / 2.0) == 0.0 && scale == 1.0;
}

double apply_gradient_ramp_window(double coordinate, const GradientRampWindow& window,
                                  GradientExtendMode mode) noexcept {
  const double scale = std::isfinite(window.scale) && window.scale > 0.0 ? window.scale : 1.0;
  const double pivot = std::isfinite(window.pivot) ? window.pivot : 0.0;
  const double offset = std::isfinite(window.offset) ? window.offset : 0.0;
  const double scaled = (coordinate - pivot) / scale + pivot;
  // Repeat and Reflect already wrap: Offset slides their pattern without new seams.
  if (mode != GradientExtendMode::pad) return apply_gradient_extend(scaled - offset, mode);
  // Pad turns the colors inside the ramp as a loop; whole turns keep both ends.
  double u = apply_gradient_extend(scaled, mode);
  const double turn = offset - std::floor(offset);
  if (turn > 0.0) {
    u -= turn;
    if (u < 0.0) u += 1.0;
  }
  return u;
}

GradientRampWindow gradient_ramp_window(const FillMaterialIntent& material) noexcept {
  return {material.ramp_offset, material.ramp_scale, material.ramp_pivot};
}

std::vector<GradientSample> reduce_gradient_samples(
    const std::vector<GradientSample>& samples, std::size_t requested_count) {
  if (samples.size() <= 2U) return samples;
  const std::size_t count = std::clamp<std::size_t>(requested_count, 2U, samples.size());
  if (count == samples.size()) return samples;
  std::vector<std::size_t> retained{0U, samples.size() - 1U};
  while (retained.size() < count) {
    std::ranges::sort(retained);
    std::size_t best{};
    double best_error = -1.0;
    bool found{};
    for (std::size_t segment = 1; segment < retained.size(); ++segment) {
      const auto left_index = retained[segment - 1U];
      const auto right_index = retained[segment];
      const auto& left = samples[left_index];
      const auto& right = samples[right_index];
      const double span = right.offset - left.offset;
      for (std::size_t index = left_index + 1U; index < right_index; ++index) {
        const double ratio = span > 1.0e-12
            ? (samples[index].offset - left.offset) / span : 0.0;
        const auto error_channel = [&](double current, double low, double high) {
          const double expected = low + (high - low) * ratio;
          const double difference = current - expected;
          return difference * difference;
        };
        // Compare full-precision channels in one explicit encoding, sRGB, so
        // mixed-space samples and fractional channels rank consistently.
        const auto color = color_in_space(samples[index].color, ColorSpace::srgb);
        const auto low = color_in_space(left.color, ColorSpace::srgb);
        const auto high = color_in_space(right.color, ColorSpace::srgb);
        const double error = error_channel(color.red, low.red, high.red) +
            error_channel(color.green, low.green, high.green) +
            error_channel(color.blue, low.blue, high.blue) +
            error_channel(color.alpha, low.alpha, high.alpha);
        if (error > best_error) { best_error = error; best = index; found = true; }
      }
    }
    if (!found) break;
    retained.push_back(best);
  }
  std::ranges::sort(retained);
  std::vector<GradientSample> result;
  result.reserve(retained.size());
  for (const auto index : retained) result.push_back(samples[index]);
  return result;
}

bool valid_fill_material(const FillMaterialIntent& value) noexcept {
  if (!std::isfinite(value.ramp_offset) || std::abs(value.ramp_offset) > 1000000.0 ||
      !std::isfinite(value.ramp_scale) || value.ramp_scale < 0.001 || value.ramp_scale > 1000.0 ||
      !std::isfinite(value.ramp_pivot) || std::abs(value.ramp_pivot) > 1000000.0 ||
      index_gradient_spacing_name(value.index_spacing).empty() ||
      (value.index_spacing != IndexGradientSpacing::ends && value.index_spacing != IndexGradientSpacing::loop))
    return false;
  if (value.version == 0U || !finite_affine(value.mapping_transform) ||
      (value.extend != GradientExtendMode::pad &&
       value.extend != GradientExtendMode::repeat &&
       value.extend != GradientExtendMode::reflect) ||
      blend_color_space_name(value.interpolation).empty() || !std::isfinite(value.scale) ||
      value.scale <= 0.0 || value.octaves < 1U || value.octaves > 8U ||
      !std::isfinite(value.lacunarity) || value.lacunarity <= 0.0 ||
      !std::isfinite(value.gain) || value.gain < 0.0 || value.gain > 1.0 ||
      !std::isfinite(value.distance) || value.distance <= 0.0 ||
      !std::isfinite(value.sdf_offset.x) || !std::isfinite(value.sdf_offset.y) ||
      !std::isfinite(value.sdf_rotation) || !std::isfinite(value.sdf_scale.x) ||
      !std::isfinite(value.sdf_scale.y) || value.sdf_scale.x <= 0.0 ||
      value.sdf_scale.y <= 0.0 || !std::isfinite(value.sdf_pivot_offset.x) ||
      !std::isfinite(value.sdf_pivot_offset.y) ||
      (value.sdf_pivot != SdfPivotMode::source_center &&
       value.sdf_pivot != SdfPivotMode::fill_center) ||
      (value.sdf_scale_mode != SdfScaleMode::euclidean &&
       value.sdf_scale_mode != SdfScaleMode::anisotropic)) return false;
  if (value.type == FillMaterialType::unknown)
    return !value.type_discriminator.empty();
  if (value.type == FillMaterialType::noise &&
      !valid_scalar_noise_settings(value.noise)) return false;
  if (value.type_discriminator != fill_material_type_name(value.type) ||
      !value.opaque_payload.empty() || value.stops.size() > 256U) return false;
  if (value.freeform_points.size() > 16U ||
      (value.type == FillMaterialType::freeform_gradient && value.freeform_points.size() < 4U)) return false;
  for (std::size_t i = 0; i < value.freeform_points.size(); ++i) {
    const auto& point = value.freeform_points[i];
    if (point.id.text().empty() || !valid_color(point.color) ||
        !std::isfinite(point.uv.x) || point.uv.x < 0.0 || point.uv.x > 1.0 ||
        !std::isfinite(point.uv.y) || point.uv.y < 0.0 || point.uv.y > 1.0 ||
        !std::isfinite(point.opacity) || point.opacity < 0.0 || point.opacity > 1.0) return false;
    for (std::size_t j = 0; j < i; ++j)
      if (point.id == value.freeform_points[j].id) return false;
  }
  // SDF does not evaluate the shared mapping-space/axis transform; its own
  // source-contour transform remains independent authored intent.
  if (value.sdf_source && value.sdf_source->text().empty()) return false;
  if ((value.pattern_source && value.pattern_source->text().empty()) ||
      !std::isfinite(value.pattern_offset.x) || !std::isfinite(value.pattern_offset.y) ||
      !std::isfinite(value.pattern_rotation) || !std::isfinite(value.pattern_scale) ||
      value.pattern_scale < 0.001 || value.pattern_scale > 1000.0 ||
      (value.pattern_mapping != PatternPaintMapping::object && value.pattern_mapping != PatternPaintMapping::canvas))
    return false;
  if (data_gradient_channel_name(value.data_channel).empty() || !std::isfinite(value.data_low) ||
      !std::isfinite(value.data_high) || std::abs(value.data_low) > 1000000.0 ||
      std::abs(value.data_high) > 1000000.0) return false;
  if ((value.curvature_source && value.curvature_source->text().empty()) ||
      !valid_curvature_settings(value.curvature) || curvature_name(value.curvature_mapping).empty() ||
      value.curvature_occluders.size() > kMaxCurvatureListEntries) return false;
  for (std::size_t i = 0; i < value.curvature_occluders.size(); ++i)
    if (value.curvature_occluders[i].text().empty() ||
        std::find(value.curvature_occluders.begin(), value.curvature_occluders.begin() + std::ptrdiff_t(i),
                  value.curvature_occluders[i]) != value.curvature_occluders.begin() + std::ptrdiff_t(i)) return false;
  if ((value.thickness_source && value.thickness_source->text().empty()) || !valid_thickness_settings(value.thickness))
    return false;
  if (value.sampling) {
    if (value.sampling->raw_stops.size() < 2U ||
        value.sampling->raw_stops.size() > 1024U ||
        value.sampling->color_count < 2U ||
        value.sampling->color_count > value.sampling->raw_stops.size() ||
        !std::ranges::is_sorted(value.sampling->raw_stops, {},
                                &GradientSample::offset) ||
        !std::ranges::all_of(value.sampling->raw_stops, [](const GradientSample& sample) {
          return valid_color(sample.color) && std::isfinite(sample.offset) && sample.offset >= 0.0 &&
              sample.offset <= 1.0;
        })) return false;
  }
  return std::ranges::all_of(value.stops, [](const GradientStop& stop) {
    return valid_color(stop.color) && !stop.id.text().empty() && std::isfinite(stop.offset) &&
        stop.offset >= 0.0 && stop.offset <= 1.0;
  });
}

Point material_coordinate(const FillMaterialIntent& material,
                          const MaterialSampleContext& context,
                          bool* used_zero_extent) noexcept {
  bool zero = false;
  Point source;
  if (material.type == FillMaterialType::noise) {
    if (material.noise.mapping == ScalarNoiseMapping::canvas)
      source = {context.world.x / kScalarNoiseObjectUnit, -context.world.y / kScalarNoiseObjectUnit};
    else source = transform_point(scalar_noise_mapping_transform(
        material.noise.mapping, context.object_bounds), context.object_local);
    zero = material.noise.mapping == ScalarNoiseMapping::object_bounds &&
        (context.object_bounds.width == 0 || context.object_bounds.height == 0);
  } else if (material.type == FillMaterialType::freeform_gradient ||
             material.mapping_space == MappingSpace::object_bounds) {
    if (context.object_bounds.width == 0.0) {
      source.x = 0.5;
      zero = true;
    } else {
      source.x = (context.object_local.x - context.object_bounds.x) /
          context.object_bounds.width;
    }
    if (context.object_bounds.height == 0.0) {
      source.y = 0.5;
      zero = true;
    } else {
      source.y = (context.object_bounds.y + context.object_bounds.height -
                  context.object_local.y) / context.object_bounds.height;
    }
  } else {
    source = {context.world.x, -context.world.y};
  }
  if (used_zero_extent) *used_zero_extent = zero;
  return {material.mapping_transform.a * source.x +
              material.mapping_transform.c * source.y + material.mapping_transform.tx,
          material.mapping_transform.b * source.x +
              material.mapping_transform.d * source.y + material.mapping_transform.ty};
}

double material_ramp_coordinate(const FillMaterialIntent& material, Point q) noexcept {
  switch (material.type) {
    case FillMaterialType::linear_gradient: return q.x;
    case FillMaterialType::radial_gradient:
      return std::sqrt(q.x * q.x + q.y * q.y);
    case FillMaterialType::conic_gradient: {
      const double angle = (q.x == 0.0 && q.y == 0.0) ? 0.0 : std::atan2(q.y, q.x);
      const double turns = angle / (2.0 * kPi);
      return turns - std::floor(turns);
    }
    case FillMaterialType::diamond_gradient:
      return std::abs(q.x) + std::abs(q.y);
    case FillMaterialType::noise: {
      const auto sampled = sample_scalar_noise(material.noise, {1.0, 1.0}, q);
      return sampled ? (*sampled + 1.0) * 0.5 : 0.0;
    }
    case FillMaterialType::perlin_fbm: return perlin_fbm(material, q);
    case FillMaterialType::worley: return worley_f1(material, q);
    case FillMaterialType::sdf_gradient:
    case FillMaterialType::index_gradient:
    case FillMaterialType::freeform_gradient:
    case FillMaterialType::pattern:
    case FillMaterialType::data_gradient:
    case FillMaterialType::curvature:
    case FillMaterialType::thickness:
    case FillMaterialType::solid:
    case FillMaterialType::unknown: return 0.0;
  }
  return 0.0;
}

LinearRgba sample_fill_material(const FillMaterialIntent& material,
                                Point q, Color solid) noexcept {
  // SDF and Pattern paints need evaluated sources; the renderer owns them.
  if (material.type == FillMaterialType::unknown || material.type == FillMaterialType::sdf_gradient ||
      material.type == FillMaterialType::pattern) return {};
  // Without an evaluated channel a Data Gradient shows its Min color.
  if (material.type == FillMaterialType::data_gradient)
    return sample_data_fill_material(material, material.data_low);
  // Without a prepared analysis a Curvature Fill shows its no-influence color.
  if (material.type == FillMaterialType::curvature) return sample_curvature_fill_material(material, 0.0, 0.0);
  // Without a prepared medial axis a Thickness Fill shows its Min color.
  if (material.type == FillMaterialType::thickness)
    return sample_thickness_fill_material(material, material.thickness.min_thickness);
  if (material.type == FillMaterialType::solid) return linear_color(solid);
  if (material.type == FillMaterialType::freeform_gradient)
    return freeform_sample(material, q);
  if (material.type == FillMaterialType::index_gradient)
    return sample_index_gradient(material.stops, 0, 1, gradient_ramp_window(material), material.index_spacing,
        material.index_reverse, material.extend, material.interpolation, material.longest_hue_route);
  return ramp_sample(material.stops, apply_gradient_ramp_window(material_ramp_coordinate(material, q),
      gradient_ramp_window(material), material.extend), material.interpolation, material.longest_hue_route);
}

LinearRgba sample_sdf_fill_material(const FillMaterialIntent& material,
                                    double inward_distance) noexcept {
  if (material.type != FillMaterialType::sdf_gradient ||
      !std::isfinite(inward_distance) || material.distance <= 0.0) return {};
  return ramp_sample(material.stops, apply_gradient_ramp_window(inward_distance / material.distance,
      gradient_ramp_window(material), material.extend), material.interpolation, material.longest_hue_route);
}

double curvature_ramp_coordinate(CurvatureRampMapping mapping, double concave, double convex) noexcept {
  return mapping == CurvatureRampMapping::signed_lobes ? 0.5 + 0.5 * (convex - concave) : std::max(concave, convex);
}

LinearRgba sample_thickness_fill_material(const FillMaterialIntent& material, double thickness) noexcept {
  if (material.type != FillMaterialType::thickness || !std::isfinite(thickness)) return {};
  return ramp_sample(material.stops, apply_gradient_ramp_window(thickness_coordinate(material.thickness, thickness),
      gradient_ramp_window(material), material.extend), material.interpolation, material.longest_hue_route);
}

LinearRgba sample_curvature_fill_material(const FillMaterialIntent& material, double concave, double convex) noexcept {
  if (material.type != FillMaterialType::curvature || !std::isfinite(concave) || !std::isfinite(convex)) return {};
  return ramp_sample(material.stops, apply_gradient_ramp_window(
      curvature_ramp_coordinate(material.curvature_mapping, concave, convex), gradient_ramp_window(material),
      material.extend), material.interpolation, material.longest_hue_route);
}

LinearRgba sample_data_fill_material(const FillMaterialIntent& material, double value) noexcept {
  if (material.type != FillMaterialType::data_gradient || !std::isfinite(value)) return {};
  const double span = material.data_high - material.data_low;
  // A zero span steps from the first to the last color at the shared value.
  const double t = span != 0.0 ? (value - material.data_low) / span : value >= material.data_high ? 1.0 : 0.0;
  return ramp_sample(material.stops, apply_gradient_ramp_window(t, gradient_ramp_window(material), material.extend),
                     material.interpolation, material.longest_hue_route);
}

LinearRgba sample_fill_material(const FillMaterialIntent& material,
                                const MaterialSampleContext& context,
                                Color solid, bool* used_zero_extent) noexcept {
  if (material.type == FillMaterialType::index_gradient) {
    if (used_zero_extent) *used_zero_extent = false;
    return sample_index_gradient(material.stops, context.member_index, context.member_count,
        gradient_ramp_window(material), material.index_spacing, material.index_reverse, material.extend,
        material.interpolation, material.longest_hue_route);
  }
  if (material.type == FillMaterialType::sdf_gradient) {
    if (used_zero_extent) *used_zero_extent = false;
    return {};
  }
  return sample_fill_material(material,
                              material_coordinate(material, context, used_zero_extent), solid);
}

LinearRgba sample_gradient_ramp(const std::vector<GradientStop>& stops, double coordinate,
    BlendColorSpace interpolation, bool longest_hue_route) noexcept {
  return ramp_sample(stops, apply_gradient_extend(coordinate, GradientExtendMode::pad), interpolation, longest_hue_route);
}

LinearRgba sample_index_gradient(const std::vector<GradientStop>& stops,
    std::uint32_t index, std::uint32_t count, const GradientRampWindow& window, IndexGradientSpacing spacing,
    bool reverse, GradientExtendMode extend, BlendColorSpace interpolation, bool longest_hue_route) noexcept {
  count = std::max(count, 1U);
  auto member = std::min(index, count - 1U);
  if (reverse && spacing == IndexGradientSpacing::loop) member = count - 1U - member;
  double t = spacing == IndexGradientSpacing::loop ? static_cast<double>(member) / count
      : count > 1U ? static_cast<double>(member) / (count - 1U) : 0.0;
  // Ends spacing reverses the ramp, so a single reversed member takes the end color.
  if (reverse && spacing == IndexGradientSpacing::ends) t = 1.0 - t;
  return ramp_sample(stops, apply_gradient_ramp_window(t, window, extend), interpolation, longest_hue_route);
}

}  // namespace vecto::core
