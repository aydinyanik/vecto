#pragma once
#include "canvas_background_palette.hpp"
#include "skia_lucide_icons.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include <algorithm>
#include <cmath>

namespace vecto::renderer::detail {
inline void draw_parameter_handle(SkCanvas& canvas, SkPoint center,
    ParameterHandleSymbol symbol, double dpi, SkColor fill,
    SkColor outline = SkColorSetRGB(212,134,67), SkColor glyph = SK_ColorBLACK) {
  SkPaint paint; paint.setAntiAlias(true);
  // Free-position/lattice points retain their small unlabelled affordance.
  const float radius = static_cast<float>((symbol == ParameterHandleSymbol::none
      ? 5.5 : kParameterHandleRadius) * dpi);
  paint.setColor(fill);
  canvas.drawCircle(center.x(),center.y(),radius,paint);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(static_cast<float>(1.5*dpi)); paint.setColor(outline);
  canvas.drawCircle(center.x(),center.y(),radius,paint);
  if (symbol == ParameterHandleSymbol::none) return;
  canvas.save();
  canvas.translate(center.x(),center.y());
  canvas.scale(static_cast<float>(16.0*dpi/24.0),static_cast<float>(16.0*dpi/24.0));
  canvas.translate(-12,-12);
  paint.setColor(glyph); paint.setStrokeWidth(2);
  paint.setStrokeCap(SkPaint::kRound_Cap); paint.setStrokeJoin(SkPaint::kRound_Join);
  canvas.drawPath(parameter_symbol_path(symbol),paint);
  canvas.restore();
}

inline SkColor parameter_palette_color(const core::Color& color) {
  const auto byte = [](double value) {
    return static_cast<U8CPU>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
  };
  return SkColorSetARGB(byte(color.alpha), byte(color.red), byte(color.green), byte(color.blue));
}

inline void draw_themed_parameter_handle(SkCanvas& canvas, SkPoint center,
    ParameterHandleSymbol symbol, double dpi, const CanvasBackgroundPalette& palette,
    bool hovered, bool read_only) {
  const auto icon = parameter_palette_color(palette.view_control_icon);
  draw_parameter_handle(canvas, center, symbol, dpi,
      read_only ? SK_ColorTRANSPARENT : parameter_palette_color(
          hovered ? palette.view_control_active : palette.view_control), icon, icon);
}
} // namespace vecto::renderer::detail
