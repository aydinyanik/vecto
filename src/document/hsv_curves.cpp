#include "vecto/core/hsv_curves.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/profile_animation.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
void apply_hsv_curves_patch(HsvCurvesSettings& value, const HsvCurvesPatch& patch) {
#define HSV_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "vecto/core/hsv_curves_fields.inc"
#undef HSV_FIELD
}
bool valid_hsv_curves(const HsvCurvesSettings& value) noexcept {
#define HSV_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!std::isfinite(double(value.MEMBER)) || double(value.MEMBER) < LOW || double(value.MEMBER) > HIGH) return false;
#include "vecto/core/hsv_curves_fields.inc"
#undef HSV_FIELD
  for (const auto& curve : value.curves) {
    if (curve.size() < 2 || curve.size() > 64 || curve.front().position != 0 || curve.back().position != 1) return false;
    for (std::size_t i = 0; i < curve.size(); ++i) {
      const auto& p = curve[i];
      const double previous = i ? curve[i - 1].position : 0, next = i + 1 < curve.size() ? curve[i + 1].position : 1;
      if (!is_uuid_v7(p.id.text()) || !std::isfinite(p.position) || !std::isfinite(p.value) ||
          !std::isfinite(p.in_handle.x) || !std::isfinite(p.in_handle.y) ||
          !std::isfinite(p.out_handle.x) || !std::isfinite(p.out_handle.y) ||
          (i && p.position <= previous) || p.position < 0 || p.position > 1 || p.value < -1 || p.value > 1 ||
          p.in_handle.x > 0 || p.out_handle.x < 0 || p.position + p.in_handle.x < previous ||
          p.position + p.out_handle.x > next || p.value + p.in_handle.y < -1 || p.value + p.in_handle.y > 1 ||
          p.value + p.out_handle.y < -1 || p.value + p.out_handle.y > 1) return false;
    }
  }
  return true;
}
std::vector<SplineProfilePoint> default_hsv_curve(std::size_t channel) {
  const std::size_t segments = channel < 3 ? 6 : 2;
  std::vector<SplineProfilePoint> points;
  for (std::size_t i = 0; i <= segments; ++i)
    points.push_back({make_uuid_v7(), double(i) / segments, 0,
        {i ? -1.0 / (3 * segments) : 0, 0}, {i < segments ? 1.0 / (3 * segments) : 0, 0}});
  return points;
}
std::string hsv_curve_point_field(std::size_t channel, const Uuid& point, std::string_view field) {
  return channel < kHsvCurveNames.size() ? "hsv." + std::string(kHsvCurveNames[channel]) + ".point." + point.text() + "." + std::string(field) : std::string{};
}
bool hsv_curve_field_used(std::size_t channel, std::string_view field, std::size_t point, std::size_t count) noexcept {
  if (!profile_animation_field_used(field, point, count)) return false;
  return channel >= 3 || !((point + 1 == count && (field == "value" || field == "in.y")) ||
                           (point == 0 && field == "out.y"));
}
void normalize_hsv_seam(std::vector<SplineProfilePoint>& points) noexcept {
  if (points.size() < 2) return;
  points.back().value = points.front().value;
  points.front().out_handle.y = 0; points.back().in_handle.y = 0;
}
std::array<double, 6> hsv_curve_amounts(const HsvCurvesSettings& s) noexcept {
  return {s.hue_hue_amount, s.hue_saturation_amount, s.hue_brightness_amount,
      s.luminance_saturation_amount, s.saturation_saturation_amount, s.saturation_brightness_amount};
}
std::array<bool, 6> hsv_curve_enabled(const HsvCurvesSettings& s) noexcept {
  return {s.hue_hue_enabled, s.hue_saturation_enabled, s.hue_brightness_enabled,
      s.luminance_saturation_enabled, s.saturation_saturation_enabled, s.saturation_brightness_enabled};
}
double sample_hsv_curve(const std::vector<SplineProfilePoint>& points, double x, bool circular) noexcept {
  if (points.size() < 2) return 0;
  if (!circular) return std::clamp(evaluate_spline_profile(points, std::clamp(x, 0.0, 1.0)).value_or(0.0), -1.0, 1.0);
  x -= std::floor(x);
  const auto upper = std::ranges::upper_bound(points, x, {}, &SplineProfilePoint::position);
  const auto i = static_cast<std::size_t>(std::max(std::ptrdiff_t{0}, upper - points.begin() - 1));
  const auto& a = points[i]; const auto& b = points[i + 1];
  const double ay = a.value, by = i + 2 == points.size() ? points.front().value : b.value;
  double cy = ay + a.out_handle.y, dy = by + b.in_handle.y;
  // The endpoints are one circular knot. A horizontal shared seam tangent is
  // exact and bounded; all interior Bézier handles retain their authored meaning.
  if (i == 0) cy = ay;
  if (i + 2 == points.size()) dy = by;
  const auto cubic = [](double p, double q, double r, double s, double t) {
    const double u = 1 - t; return u*u*u*p + 3*u*u*t*q + 3*u*t*t*r + t*t*t*s;
  };
  double low = 0, high = 1;
  for (int iteration = 0; iteration < 22; ++iteration) {
    const double t = (low + high) / 2;
    if (cubic(a.position, a.position + a.out_handle.x, b.position + b.in_handle.x, b.position, t) < x) low = t;
    else high = t;
  }
  return std::clamp(cubic(ay, cy, dy, by, (low + high) / 2), -1.0, 1.0);
}
std::vector<SplineProfilePoint> hsv_curve_range(const std::vector<SplineProfilePoint>& source,
    double center, double width, bool circular) {
  auto result = source;
  width = std::clamp(width, .001, .5);
  for (const double offset : {-width, 0.0, width}) {
    double x = center + offset;
    x = circular ? x - std::floor(x) : std::clamp(x, 0.0, 1.0);
    const auto found = std::ranges::find_if(result, [x](const auto& point) { return std::abs(point.position - x) < .001; });
    if (found != result.end()) {
      if (offset != 0) {found->value=0;found->in_handle.y=0;found->out_handle.y=0;}
      continue;
    }
    result.push_back({make_uuid_v7(), x, offset == 0 ? sample_hsv_curve(source, x, circular) : 0, {}, {}});
  }
  std::ranges::sort(result, {}, &SplineProfilePoint::position);
  for (std::size_t i = 0; i < result.size(); ++i) {
    auto& p = result[i];
    const double before=i?p.position-result[i-1].position:0;
    const double after=i+1<result.size()?result[i+1].position-p.position:0;
    if (std::ranges::find(source,p.id,&SplineProfilePoint::id)==source.end()) {
      p.in_handle={-before/3,0};p.out_handle={after/3,0};
    } else {
      p.in_handle.x=std::clamp(p.in_handle.x,-before,0.0);
      p.out_handle.x=std::clamp(p.out_handle.x,0.0,after);
    }
  }
  if (circular) result.back().value = result.front().value;
  return result;
}
std::array<double, 3> rgb_hsv(std::array<double, 3> c) noexcept {
  const double high = std::max({c[0], c[1], c[2]}), low = std::min({c[0], c[1], c[2]}), chroma = high - low;
  double hue = 0;
  if (chroma > 1e-12) {
    hue = high == c[0] ? (c[1] - c[2]) / chroma : high == c[1] ? (c[2] - c[0]) / chroma + 2 : (c[0] - c[1]) / chroma + 4;
    hue /= 6; hue -= std::floor(hue);
  }
  return {hue, high > 1e-12 ? chroma / high : 0, high};
}
} // namespace vecto::core
