#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/lens_flare.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

// Lens Flare response curves and time functions (LF-2a): how an element's brightness
// follows the light's position, and the seeded Flicker / Shimmer over artboard time.
namespace vecto::core {
namespace {
constexpr std::array curves{
    LensFlareCurve{"center_response", "Center Distance", "Light distance from the Lens Center",
                   &LensFlareElement::center_response, &LensFlareElementPatch::center_response},
    LensFlareCurve{"edge_response", "Edge Trigger", "Light inside, on or past the frame edge",
                   &LensFlareElement::edge_response, &LensFlareElementPatch::edge_response},
    LensFlareCurve{"angle_response", "Light Angle", "Light direction around the Lens Center",
                   &LensFlareElement::angle_response, &LensFlareElementPatch::angle_response},
};

bool finite(double value) noexcept { return std::isfinite(value); }

// Each Pulse seed moves the beats by this part of a beat. Seed 1, the default, flashes at time 0.
constexpr double kPulseSeedStep = .6180339887498949;

// One beat per whole number: full at the beat, a quick decay, then a short rise into the next.
double pulse_envelope(double beats) noexcept {
  const double phase = beats - std::floor(beats);
  const double rise = std::clamp((phase - .85) / .15, 0., 1.);
  return std::max(std::exp(-phase / .22), rise * rise);
}

// A stable hash of (seed, step) in [0, 1).
double hash01(std::uint32_t seed, std::int64_t step) noexcept {
  auto value = std::uint64_t(seed) * 0x9E3779B97F4A7C15ull + std::uint64_t(step) * 0xD1B54A32D192ED03ull;
  value ^= value >> 31;
  value *= 0x7FB5D329728EA185ull;
  value ^= value >> 27;
  value *= 0x81DADEF4BC2DD44Dull;
  value ^= value >> 33;
  return double(value >> 11) / 9007199254740992.;
}

// Value noise in [0, 1] with a smooth (C1) step between whole-number positions.
double smooth_noise(std::uint32_t seed, double x) noexcept {
  const double cell = std::floor(x);
  const double f = x - cell;
  const double u = f * f * (3. - 2. * f);
  const auto step = std::int64_t(cell);
  return hash01(seed, step) + (hash01(seed, step + 1) - hash01(seed, step)) * u;
}

// Two octaves: a slow drift with a faster ripple on top.
double drift(std::uint32_t seed, double x) noexcept {
  return .65 * smooth_noise(seed, x) + .35 * smooth_noise(seed ^ 0x5bd1e995u, 2.7 * x + 11.3);
}
} // namespace

std::span<const LensFlareCurve> lens_flare_curves() noexcept { return curves; }

const LensFlareCurve* find_lens_flare_curve(std::string_view field) noexcept {
  const auto found = std::ranges::find(curves, field, &LensFlareCurve::field);
  return found == curves.end() ? nullptr : &*found;
}

// The shared profile rules (ordered positions from 0 to 1, handles inside their
// neighbours) with values in 0..1.
bool valid_lens_flare_curve(const std::vector<SplineProfilePoint>& curve) noexcept {
  if (curve.empty()) return true;
  if (curve.size() < 2 || curve.size() > kLensFlareMaxCurvePoints || curve.front().position != 0. ||
      curve.back().position != 1.) return false;
  const auto inside = [](double value) { return value >= 0. && value <= 1.; };
  for (std::size_t index = 0; index < curve.size(); ++index) {
    const auto& point = curve[index];
    const double previous = index == 0 ? 0. : curve[index - 1].position;
    const double next = index + 1 == curve.size() ? 1. : curve[index + 1].position;
    if (!is_uuid_v7(point.id.text()) || !finite(point.position) || !finite(point.value) ||
        !finite(point.in_handle.x) || !finite(point.in_handle.y) || !finite(point.out_handle.x) ||
        !finite(point.out_handle.y)) return false;
    if ((index > 0 && point.position <= previous) || !inside(point.position) || !inside(point.value) ||
        point.in_handle.x > 0. || point.out_handle.x < 0. || point.position + point.in_handle.x < previous ||
        point.position + point.out_handle.x > next || !inside(point.value + point.in_handle.y) ||
        !inside(point.value + point.out_handle.y)) return false;
  }
  return true;
}

std::vector<SplineProfilePoint> flat_lens_flare_curve() {
  return {{make_uuid_v7(), 0., 1., {}, {.25, 0.}}, {make_uuid_v7(), 1., 1., {-.25, 0.}, {}}};
}

std::array<double, 3> lens_flare_curve_inputs(Point light, Point center, Rect frame) noexcept {
  const double half_diagonal = std::max(.5 * std::hypot(frame.width, frame.height), 1.);
  const double dx = light.x - center.x;
  const double dy = light.y - center.y;
  const double distance = std::clamp(std::hypot(dx, dy) / half_diagonal, 0., 1.);

  // Signed distance to the frame edge: positive inside, negative outside.
  const double outside_x = std::max({frame.x - light.x, 0., light.x - (frame.x + frame.width)});
  const double outside_y = std::max({frame.y - light.y, 0., light.y - (frame.y + frame.height)});
  const double inside = outside_x > 0 || outside_y > 0
      ? -std::hypot(outside_x, outside_y)
      : std::min({light.x - frame.x, frame.x + frame.width - light.x, light.y - frame.y,
                  frame.y + frame.height - light.y});
  const double margin = std::max(.25 * std::min(frame.width, frame.height), 1.);
  const double edge = std::clamp(.5 - inside / (2. * margin), 0., 1.);

  // Counter-clockwise on screen from the right (artboard y grows downwards).
  double turn = std::atan2(-dy, dx) / (2. * std::numbers::pi);
  if (turn < 0) turn += 1.;
  return {distance, edge, std::clamp(turn, 0., 1.)};
}

double lens_flare_curve_gain(const LensFlareElement& element, const std::array<double, 3>& inputs) noexcept {
  double gain = 1.;
  for (std::size_t i = 0; i < curves.size(); ++i) {
    const auto& curve = element.*curves[i].member;
    if (curve.empty()) continue;
    gain *= std::clamp(evaluate_spline_profile(curve, inputs[i]).value_or(1.), 0., 1.);
  }
  return gain;
}

double lens_flare_flicker_gain(const LensFlareSettings& settings, double seconds) noexcept {
  if (settings.flicker <= 0 || !finite(seconds)) return 1.;
  const auto seed = std::uint32_t(std::lround(settings.flicker_seed)) * 2654435761u + 0x6a09e667u;
  const double t = seconds * settings.flicker_speed;
  double dip = 0;
  if (settings.flicker_style == LensFlareFlickerStyle::pulse) {
    dip = 1. - pulse_envelope(t + (std::lround(settings.flicker_seed) - 1) * kPulseSeedStep);
  } else if (settings.flicker_style == LensFlareFlickerStyle::twitchy) {
    // Holds each step, mostly near full and now and then dropping hard.
    const double h = hash01(seed, std::int64_t(std::floor(t)));
    dip = h > .6 ? (h - .6) / .4 : .2 * h;
  } else {
    dip = drift(seed, t);
  }
  return std::clamp(1. - settings.flicker * dip, 0., 1.);
}

double lens_flare_shimmer_gain(double amount, double speed, std::uint32_t seed, double seconds) noexcept {
  if (amount <= 0 || !finite(seconds)) return 1.;
  return std::clamp(1. - amount * drift(seed, seconds * speed), 0., 1.);
}

bool lens_flare_time_driven(const LensFlareSettings& settings) noexcept {
  if (settings.flicker > 0 && settings.flicker_speed > 0) return true;
  return std::ranges::any_of(settings.elements, [&settings](const LensFlareElement& element) {
    if (!element.enabled || element.amount <= 0) return false;
    if (element.shimmer > 0 && element.shimmer_speed > 0) return true;
    if (element.kind == LensFlareElementKind::lens_orbs && element.drift > 0) return true;
    if (element.kind == LensFlareElementKind::chroma_fan && element.fog > 0 &&
        (settings.fog_evolution > 0 || element.fog_drift != 0))
      return true;
    return (element.kind == LensFlareElementKind::sparkle || element.kind == LensFlareElementKind::shimmer) &&
        element.speed > 0;
  });
}
} // namespace vecto::core
