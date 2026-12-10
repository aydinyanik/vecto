#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

DrawingTween resolved_drawing_tween(const Document& document, const DrawingTween& base) {
  auto result = base;
  auto cursor = base;
  std::vector<std::pair<Uuid, Uuid>> visited;
  for (int depth = 0; depth < 64 && !cursor.easing_source.text().empty(); ++depth) {
    const auto source_key = std::pair{cursor.easing_layer, cursor.easing_source};
    if (std::ranges::find(visited, source_key) != visited.end()) break;
    visited.push_back(source_key);
    const auto* group = document.find_group(cursor.easing_layer);
    if (!group || !group->drawing_sheet) break;
    const auto& exposures = group->drawing_sheet->exposures;
    const auto source = std::ranges::find_if(exposures, [&](const auto& e) { return e.tween && e.tween->id == cursor.easing_source; });
    if (source == exposures.end()) break;
    cursor = *source->tween;
    result.ease_in = cursor.ease_in;
    result.ease_out = cursor.ease_out;
  }
  return result;
}

std::optional<DrawingTweenFrame> drawing_tween_at(const Document& document, const DrawingSheetIntent& sheet, double frame) {
  auto result = drawing_tween_at(sheet, frame);
  if (result) {
    const auto index = drawing_tween_span_at(sheet, frame);
    const auto& exposure = sheet.exposures[*index];
    result->progress = drawing_tween_progress(resolved_drawing_tween(document, *exposure.tween), exposure.start,
                                             drawing_tween_end(sheet, *index), frame);
  }
  return result;
}

bool valid_drawing_tween(const DrawingTween& tween) noexcept {
  const auto unit = [](double v) { return std::isfinite(v) && v >= 0 && v <= 1; };
  return (tween.easing_source.text().empty() == tween.easing_layer.text().empty()) &&
         (tween.easing_source.text().empty() || (is_uuid_v7(tween.easing_source.text()) && is_uuid_v7(tween.easing_layer.text()))) &&
         is_uuid_v7(tween.id.text()) && unit(tween.ease_out) && unit(tween.ease_in) && tween.step >= 1 &&
         tween.step <= kMaximumTweenStep;
}

bool drawing_tween_live(const DrawingSheetIntent& sheet, std::size_t exposure) noexcept {
  if (exposure + 1 >= sheet.exposures.size()) return false;
  const auto& a = sheet.exposures[exposure];
  const auto& b = sheet.exposures[exposure + 1];
  return a.tween && !a.drawing.text().empty() && !b.drawing.text().empty() && b.drawing != a.drawing;
}

std::int32_t drawing_tween_end(const DrawingSheetIntent& sheet, std::size_t exposure) noexcept {
  return drawing_tween_live(sheet, exposure) ? sheet.exposures[exposure + 1].start : sheet.exposures[exposure].end;
}

std::optional<std::size_t> drawing_tween_span_at(const DrawingSheetIntent& sheet, double frame) noexcept {
  if (!std::isfinite(frame)) return std::nullopt;
  const double f = std::floor(frame);
  const auto it = std::ranges::upper_bound(sheet.exposures, f, {}, [](const DrawingExposure& e) { return double(e.start); });
  if (it == sheet.exposures.begin()) return std::nullopt;
  const auto index = std::size_t(std::prev(it) - sheet.exposures.begin());
  return sheet.exposures[index].tween && f < drawing_tween_end(sheet, index) ? std::optional{index} : std::nullopt;
}

double drawing_tween_ease(double ease_out, double ease_in, double raw) noexcept {
  // Cubic timing curve from (0, 0) to (1, 1) with handles (ease_out, 0) and
  // (1 - ease_in, 1). x(t) is monotone, so bisection finds t for x = raw.
  if (!(raw > 0)) return 0;  // the key cels are exact
  if (raw >= 1) return 1;
  const double x1 = std::clamp(ease_out, 0.0, 1.0), x2 = 1 - std::clamp(ease_in, 0.0, 1.0);
  const auto x = [&](double t) { const double u = 1 - t; return 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t; };
  double lo = 0, hi = 1;
  for (int i = 0; i < 48; ++i) {
    const double mid = (lo + hi) * 0.5;
    (x(mid) < raw ? lo : hi) = mid;
  }
  const double t = (lo + hi) * 0.5, u = 1 - t;
  return std::clamp(3 * u * t * t + t * t * t, 0.0, 1.0);
}

double drawing_tween_progress(const DrawingTween& tween, std::int32_t start, std::int32_t end, double frame) noexcept {
  if (end <= start || !std::isfinite(frame)) return 0;
  double offset = frame - start;
  if (tween.step > 1) offset = std::floor(std::floor(offset) / tween.step) * tween.step;
  return drawing_tween_ease(tween.ease_out, tween.ease_in, offset / double(end - start));
}

std::optional<DrawingTweenFrame> drawing_tween_at(const DrawingSheetIntent& sheet, double frame) noexcept {
  if (!sheet.show.empty()) return std::nullopt;
  const auto index = drawing_tween_span_at(sheet, frame);
  if (!index || !drawing_tween_live(sheet, *index)) return std::nullopt;
  const auto& a = sheet.exposures[*index];
  const auto progress = drawing_tween_progress(*a.tween, a.start, drawing_tween_end(sheet, *index), frame);
  if (progress <= 0) return std::nullopt;
  return DrawingTweenFrame{*index, a.tween->id, a.drawing, sheet.exposures[*index + 1].drawing, progress};
}

std::vector<std::int32_t> drawing_tween_frames(const DrawingSheetIntent& sheet) {
  std::vector<std::int32_t> frames;
  for (std::size_t i = 0; i < sheet.exposures.size(); ++i) {
    if (!drawing_tween_live(sheet, i)) continue;
    const auto& exposure = sheet.exposures[i];
    const auto end = drawing_tween_end(sheet, i);
    for (auto frame = std::int64_t(exposure.start) + exposure.tween->step; frame < end; frame += exposure.tween->step)
      frames.push_back(std::int32_t(frame));
  }
  return frames;
}

void drop_drawing_tween_into(DrawingSheetIntent& sheet, std::int32_t frame) noexcept {
  const auto b = std::ranges::find(sheet.exposures, frame, &DrawingExposure::start);
  if (b != sheet.exposures.end() && b != sheet.exposures.begin()) std::prev(b)->tween.reset();
}

}  // namespace vecto::core
