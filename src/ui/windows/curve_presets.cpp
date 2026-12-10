#include "curve_presets.hpp"
#include "ui_icons.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {
using core::AnimationProcedure;
using core::MotionDirection;
using core::MotionFamily;
const std::array<CurvePreset, 7> presets{{
    {"Linear", std::nullopt},
    {"Cubic Ease In", AnimationProcedure{MotionFamily::strong, MotionDirection::in}},
    {"Cubic Ease Out", AnimationProcedure{MotionFamily::strong, MotionDirection::out}},
    {"Cubic Ease In-Out", AnimationProcedure{MotionFamily::strong, MotionDirection::in_out}},
    {"Exponential Ease In", AnimationProcedure{MotionFamily::exponential, MotionDirection::in}},
    {"Exponential Ease Out", AnimationProcedure{MotionFamily::exponential, MotionDirection::out}},
    {"Exponential Ease In-Out", AnimationProcedure{MotionFamily::exponential, MotionDirection::in_out}}}};

double slope(const AnimationProcedure& procedure, double t) {
  const auto in = [&](double x) {
    return procedure.family == MotionFamily::strong ? 3 * x * x : 10 * std::exp(10 * (x - 1)) / -std::expm1(-10);
  };
  if (procedure.direction == MotionDirection::in) return in(t);
  if (procedure.direction == MotionDirection::out) return in(1 - t);
  return in(t < .5 ? 2 * t : 2 * (1 - t));
}
}  // namespace

std::span<const CurvePreset> curve_presets() { return presets; }

QIcon curve_preset_icon(const std::optional<AnimationProcedure>& procedure, qreal dpr) {
  QPixmap source(QSize(24, 24) * dpr);
  source.setDevicePixelRatio(dpr); source.fill(Qt::transparent);
  QPainter painter(&source); painter.setRenderHint(QPainter::Antialiasing);
  QPainterPath path;
  for (int i = 0; i <= 64; ++i) {
    const double t = i / 64.0;
    const double value = procedure ? core::sample_animation_procedure(*procedure, t) : t;
    const QPointF point(3 + 18 * t, 21 - 18 * value);
    if (i == 0) path.moveTo(point); else path.lineTo(point);
  }
  // Canonical neutral ink; the shared preview adapter recolors it for live themes.
  painter.setPen(QPen(Qt::white, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.drawPath(path); painter.end();
  return ui_preview_icon(std::move(source));
}

std::vector<core::SplineProfilePoint> curve_preset_profile(const CurvePreset& preset,
                                                        double minimum, double maximum) {
  const auto& procedure = preset.procedure;
  const bool exponential = procedure && procedure->family == MotionFamily::exponential;
  const bool both = procedure && procedure->direction == MotionDirection::in_out;
  const std::vector<double> positions = exponential && both ? std::vector<double>{0, 1.0 / 3, .5, 2.0 / 3, 1}
      : exponential || both ? std::vector<double>{0, .5, 1} : std::vector<double>{0, 1};
  std::vector<core::SplineProfilePoint> result;
  result.reserve(positions.size());
  for (const double x : positions) {
    const double unit = procedure ? core::sample_animation_procedure(*procedure, x) : x;
    result.push_back({{}, x, std::lerp(minimum, maximum, unit), {}, {}});
  }
  for (std::size_t i = 0; i + 1 < result.size(); ++i) {
    auto& from = result[i]; auto& to = result[i + 1];
    const double span = to.position - from.position;
    double departure = 1.0 / 3, arrival = 1.0 / 3;
    if (exponential) {
      // Weighted Hermite fits for exp(k*t), with exact endpoint slopes. Keeping
      // the outer intervals >= 1/3 also retains default authored handles when
      // Auto Key stages the preset. Maximum normalized error is below .002.
      const double k = span * (both ? 20 : 10);
      const double a = k < 4 ? .495642 : k < 6 ? .576890 : .727927;
      const double b = k < 4 ? .782140 : k < 6 ? .820674 : .865;
      const bool reverse = procedure->direction == MotionDirection::out || (both && from.position >= .5);
      departure = reverse ? 1 - b : a;
      arrival = reverse ? a : 1 - b;
    }
    const double dx_out = span * departure, dx_in = span * arrival;
    const double dy_out = (maximum - minimum) * dx_out * (procedure ? slope(*procedure, from.position) : 1);
    const double dy_in = (maximum - minimum) * dx_in * (procedure ? slope(*procedure, to.position) : 1);
    from.out_handle = {dx_out, std::clamp(from.value + dy_out, minimum, maximum) - from.value};
    to.in_handle = {-dx_in, std::clamp(to.value - dy_in, minimum, maximum) - to.value};
  }
  return result;
}

}  // namespace vecto::ui::windows
