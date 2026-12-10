#include "vecto/application/color_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::application {
namespace {

core::Color lab(core::Color color) noexcept {
  return core::color_in_space(color, core::ColorSpace::cie_lab_d50);
}

double degrees(double radians) noexcept { return radians * 180.0 / std::numbers::pi; }
double radians(double degrees) noexcept { return degrees * std::numbers::pi / 180.0; }

}  // namespace

double delta_e_2000(core::Color a, core::Color b) noexcept {
  const auto x = lab(a), y = lab(b);
  const double l1 = x.red, a1 = x.green, b1 = x.blue;
  const double l2 = y.red, a2 = y.green, b2 = y.blue;
  const double c_mean = (std::hypot(a1, b1) + std::hypot(a2, b2)) / 2;
  const double c7 = std::pow(c_mean, 7);
  const double g = .5 * (1 - std::sqrt(c7 / (c7 + std::pow(25.0, 7))));
  const double a1p = a1 * (1 + g), a2p = a2 * (1 + g);
  const double c1p = std::hypot(a1p, b1), c2p = std::hypot(a2p, b2);
  const auto hue = [](double bb, double aa) {
    if (bb == 0 && aa == 0) return 0.0;
    const double h = degrees(std::atan2(bb, aa));
    return h < 0 ? h + 360 : h;
  };
  const double h1p = hue(b1, a1p), h2p = hue(b2, a2p);
  const double dl = l2 - l1, dc = c2p - c1p;
  double dh = 0;
  if (c1p * c2p != 0) {
    dh = h2p - h1p;
    if (dh > 180) dh -= 360;
    else if (dh < -180) dh += 360;
  }
  const double d_big_h = 2 * std::sqrt(c1p * c2p) * std::sin(radians(dh / 2));
  const double l_mean = (l1 + l2) / 2, cp_mean = (c1p + c2p) / 2;
  double h_mean = h1p + h2p;
  if (c1p * c2p != 0) {
    if (std::abs(h1p - h2p) <= 180) h_mean /= 2;
    else h_mean = h_mean < 360 ? (h_mean + 360) / 2 : (h_mean - 360) / 2;
  }
  const double t = 1 - .17 * std::cos(radians(h_mean - 30)) + .24 * std::cos(radians(2 * h_mean)) +
      .32 * std::cos(radians(3 * h_mean + 6)) - .2 * std::cos(radians(4 * h_mean - 63));
  const double d_theta = 30 * std::exp(-std::pow((h_mean - 275) / 25, 2));
  const double cp7 = std::pow(cp_mean, 7);
  const double rc = 2 * std::sqrt(cp7 / (cp7 + std::pow(25.0, 7)));
  const double l50 = (l_mean - 50) * (l_mean - 50);
  const double sl = 1 + .015 * l50 / std::sqrt(20 + l50);
  const double sc = 1 + .045 * cp_mean;
  const double sh = 1 + .015 * cp_mean * t;
  const double rt = -std::sin(radians(2 * d_theta)) * rc;
  const double tl = dl / sl, tc = dc / sc, th = d_big_h / sh;
  return std::sqrt(tl * tl + tc * tc + th * th + rt * tc * th);
}

double total_ink_coverage(core::Color color) noexcept {
  const auto ink = core::color_in_space(color, core::ColorSpace::cmyk);
  return (ink.red + ink.green + ink.blue + ink.black) * 100;
}

PrintFit print_fit(core::Color color, double tolerance) noexcept {
  if (core::color_space_cmyk(color.space)) return {true, 0, color};
  const auto ink = core::color_in_space(color, core::ColorSpace::cmyk);
  const double difference = delta_e_2000(color, ink);
  return {difference <= tolerance, difference, ink};
}

}  // namespace vecto::application
