#include "skia_scene_draw_internal.hpp"
#include "skia_parameter_handle.hpp"

#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRect.h"
#include "include/effects/SkGradient.h"
#if defined(_WIN32)
#include "include/ports/SkTypeface_win.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

namespace vecto::renderer::detail {
namespace {

const sk_sp<SkTypeface>& snap_label_typeface() {
  static const sk_sp<SkTypeface> typeface = [] {
#if defined(_WIN32)
    const auto manager = SkFontMgr_New_DirectWrite();
    if (manager) {
      return manager->matchFamilyStyle(
          "Segoe UI", SkFontStyle{SkFontStyle::kSemiBold_Weight,
                                   SkFontStyle::kNormal_Width,
                                   SkFontStyle::kUpright_Slant});
    }
#endif
    return sk_sp<SkTypeface>{};
  }();
  return typeface;
}

std::array<std::uint8_t, 5> snap_label_glyph(char value) noexcept {
  value = static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
  switch (value) {
    case 'F': return {0b111, 0b100, 0b110, 0b100, 0b100};
    case 'H': return {0b101, 0b101, 0b111, 0b101, 0b101};
    case 'J': return {0b011, 0b001, 0b001, 0b101, 0b010};
    case 'K': return {0b101, 0b101, 0b110, 0b101, 0b101};
    case 'Q': return {0b010, 0b101, 0b101, 0b111, 0b011};
    case 'U': return {0b101, 0b101, 0b101, 0b101, 0b111};
    case 'W': return {0b101, 0b101, 0b111, 0b111, 0b101};
    case 'Y': return {0b101, 0b101, 0b010, 0b010, 0b010};
    case 'Z': return {0b111, 0b001, 0b010, 0b100, 0b111};
    case 'A': return {0b010, 0b101, 0b111, 0b101, 0b101};
    case 'B': return {0b110, 0b101, 0b110, 0b101, 0b110};
    case 'C': return {0b011, 0b100, 0b100, 0b100, 0b011};
    case 'D': return {0b110, 0b101, 0b101, 0b101, 0b110};
    case 'E': return {0b111, 0b100, 0b110, 0b100, 0b111};
    case 'G': return {0b011, 0b100, 0b101, 0b101, 0b011};
    case 'I': return {0b111, 0b010, 0b010, 0b010, 0b111};
    case 'L': return {0b100, 0b100, 0b100, 0b100, 0b111};
    case 'M': return {0b101, 0b111, 0b111, 0b101, 0b101};
    case 'N': return {0b101, 0b110, 0b101, 0b011, 0b101};
    case 'O': return {0b010, 0b101, 0b101, 0b101, 0b010};
    case 'P': return {0b110, 0b101, 0b110, 0b100, 0b100};
    case 'R': return {0b110, 0b101, 0b110, 0b101, 0b101};
    case 'S': return {0b011, 0b100, 0b010, 0b001, 0b110};
    case 'T': return {0b111, 0b010, 0b010, 0b010, 0b010};
    case 'V': return {0b101, 0b101, 0b101, 0b101, 0b010};
    case 'X': return {0b101, 0b101, 0b010, 0b101, 0b101};
    default: return {};
  }
}

std::string format_snap_measurement(double value) {
  if (std::abs(value) < 0.005) value = 0.0;
  std::ostringstream stream;
  stream << std::fixed << std::setprecision(2) << value;
  std::string result = stream.str();
  while (!result.empty() && result.back() == '0') result.pop_back();
  if (!result.empty() && result.back() == '.') result.pop_back();
  return result + " px";
}

void draw_snap_label_text(SkCanvas& canvas, std::string_view label, float x, float y,
                          float unit, SkPaint& paint) {
  paint.setAntiAlias(false);
  for (std::size_t glyph_index = 0; glyph_index < label.size(); ++glyph_index) {
    const auto rows = snap_label_glyph(label[glyph_index]);
    for (std::size_t row = 0; row < rows.size(); ++row) {
      for (int column = 0; column < 3; ++column) {
        if ((rows[row] & (1U << (2 - column))) == 0) continue;
        canvas.drawRect(SkRect::MakeXYWH(
            x + static_cast<float>(glyph_index * 4 + column) * unit,
            y + static_cast<float>(row) * unit, unit, unit), paint);
      }
    }
  }
  paint.setAntiAlias(true);
}

}  // namespace

void draw_maze_handles(SkCanvas& canvas, const core::CanvasProjection& projection,
    const CanvasOverlay& overlay, double device_scale) {
  for (std::size_t i=0;i<2;++i) {
    const auto p=projection.world_to_physical(overlay.maze_handles[i]);
    const auto q=projection.world_to_physical(overlay.maze_openings[i]);
    const auto color=i?SkColorSetRGB(222,100,105):SkColorSetRGB(93,184,133);
    const auto center=SkPoint::Make(static_cast<float>(p.x),static_cast<float>(p.y));
    SkPaint paint;paint.setAntiAlias(true);paint.setColor(color);
    paint.setStrokeWidth(static_cast<float>(device_scale));
    canvas.drawLine(center,SkPoint::Make(static_cast<float>(q.x),static_cast<float>(q.y)),paint);
    draw_parameter_handle(canvas,center,ParameterHandleSymbol::axes_xy,device_scale,
        overlay.maze_hovered_handle==i+1?color:SK_ColorWHITE,color);
    // Text labels share the existing overlay label font/fallback, not new icon artwork.
    const char* label=i?"E":"S";
    const float x=center.x()+static_cast<float>(15*device_scale);
    if (const auto& typeface=snap_label_typeface()) {
      SkFont font(typeface,static_cast<float>(12*device_scale));
      canvas.drawString(label,x,center.y()+static_cast<float>(4*device_scale),font,paint);
    } else draw_snap_label_text(canvas,label,x,center.y()-static_cast<float>(4*device_scale),
        static_cast<float>(1.6*device_scale),paint);
  }
}

void draw_background_grid(SkCanvas& canvas, const core::CanvasProjection& projection,
                          double logical_width, double logical_height,
                          const core::SnapPreferences& raw_preferences, core::Color color) {
  const auto preferences = core::normalized_snap_preferences(raw_preferences);
  const double logical_pitch = preferences.grid_size * projection.scale;
  if (!preferences.show_grid || logical_pitch < 9.0) return;
  const auto first = projection.view_to_world({0.0, 0.0});
  const auto last = projection.view_to_world({logical_width, logical_height});
  const double left = std::min(first.x, last.x);
  const double right = std::max(first.x, last.x);
  const double top = std::min(first.y, last.y);
  const double bottom = std::max(first.y, last.y);
  const double start_x = std::floor(left / preferences.grid_size) * preferences.grid_size;
  const double start_y = std::floor(top / preferences.grid_size) * preferences.grid_size;
  SkPaint grid;
  grid.setAntiAlias(false);
  grid.setStyle(SkPaint::kStroke_Style);
  grid.setStrokeWidth(static_cast<float>(1.0 /
      std::max(1.0e-9, projection.scale * projection.device_scale)));
  // Legacy white grid at roughly 20% more contrast: 0.06 / 0.042 alpha.
  const std::uint8_t alpha = projection.scale >= 0.7 ? 16 : 11;
  grid.setColor(SkColorSetARGB(alpha, core::sdr_byte(color.red),
      core::sdr_byte(color.green), core::sdr_byte(color.blue)));
  for (double x = start_x; x <= right; x += preferences.grid_size)
    canvas.drawLine(static_cast<float>(x), static_cast<float>(top),
                    static_cast<float>(x), static_cast<float>(bottom), grid);
  for (double y = start_y; y <= bottom; y += preferences.grid_size)
    canvas.drawLine(static_cast<float>(left), static_cast<float>(y),
                    static_cast<float>(right), static_cast<float>(y), grid);
}

void draw_pointer_grid(SkCanvas& canvas, const core::CanvasProjection& projection,
                       const CanvasOverlay& overlay, std::uint32_t pixel_width,
                       std::uint32_t pixel_height, double device_scale) {
  const auto preferences = core::normalized_snap_preferences(overlay.snap_preferences);
  if (!overlay.snapping_interaction_active || !preferences.enabled ||
      !preferences.grid || !overlay.pointer_world) return;
  const double pitch = preferences.grid_size * projection.scale * device_scale;
  if (pitch < 5.0) return;
  const double pitch_alpha = std::clamp((pitch - 5.0) / 8.0, 0.0, 1.0);
  const double radius = std::clamp(pitch / device_scale * 6.0, 170.0, 300.0) * device_scale;
  const auto pointer = projection.world_to_physical(*overlay.pointer_world);
  // One clean, strongly opaque legacy-green line. Multiply produces green on
  // white and a dark teal contrast on saturated blue without any halo/gutter.
  const std::array<SkColor4f, 3> colors{{
      {103.0F / 255.0F, 181.0F / 255.0F, 166.0F / 255.0F,
       static_cast<float>(0.92 * pitch_alpha)},
      {103.0F / 255.0F, 181.0F / 255.0F, 166.0F / 255.0F,
       static_cast<float>(0.48 * pitch_alpha)},
      {103.0F / 255.0F, 181.0F / 255.0F, 166.0F / 255.0F, 0.0F}}};
  const std::array<float, 3> positions{{0.0F, 0.55F, 1.0F}};
  const SkGradient gradient(
      SkGradient::Colors(colors, positions, SkTileMode::kClamp), {});
  auto shader = SkShaders::RadialGradient(
      SkPoint::Make(static_cast<float>(pointer.x), static_cast<float>(pointer.y)),
      static_cast<float>(radius), gradient);
  SkPathBuilder grid_builder;
  const auto origin = projection.world_to_physical({0.0, 0.0});
  double offset_x = std::fmod(origin.x, pitch);
  double offset_y = std::fmod(origin.y, pitch);
  if (offset_x < 0.0) offset_x += pitch;
  if (offset_y < 0.0) offset_y += pitch;
  for (double x = offset_x; x < pixel_width; x += pitch) {
    const float aligned = static_cast<float>(std::round(x) + 0.5);
    grid_builder.moveTo(aligned, 0.0F);
    grid_builder.lineTo(aligned, static_cast<float>(pixel_height));
  }
  for (double y = offset_y; y < pixel_height; y += pitch) {
    const float aligned = static_cast<float>(std::round(y) + 0.5);
    grid_builder.moveTo(0.0F, aligned);
    grid_builder.lineTo(static_cast<float>(pixel_width), aligned);
  }
  const SkPath grid_path = grid_builder.detach();
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setShader(shader);
  paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
  paint.setBlendMode(SkBlendMode::kMultiply);
  canvas.drawPath(grid_path, paint);
}

void draw_snapping_feedback(SkCanvas& canvas, const core::CanvasProjection& projection,
                            const CanvasOverlay& overlay, std::uint32_t pixel_width,
                            std::uint32_t pixel_height, double device_scale) {
  if (overlay.snapping_feedback.empty()) return;
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(SkColorSetARGB(235, 255, 113, 146));
  paint.setStrokeWidth(static_cast<float>(1.0 * device_scale));
  paint.setStyle(SkPaint::kStroke_Style);
  for (const auto& primitive : overlay.snapping_feedback) {
    const auto first = projection.world_to_physical(primitive.first);
    if (primitive.kind == core::SnapOverlayPrimitive::Kind::point) {
      const float x = static_cast<float>(first.x), y = static_cast<float>(first.y);
      const float radius = static_cast<float>(5.0 * device_scale);
      canvas.drawCircle(x, y, radius, paint);
      canvas.drawLine(x - radius * 1.5F, y, x + radius * 1.5F, y, paint);
      canvas.drawLine(x, y - radius * 1.5F, x, y + radius * 1.5F, paint);
    } else if (primitive.kind == core::SnapOverlayPrimitive::Kind::line) {
      const auto second = projection.world_to_physical(primitive.second);
      canvas.drawLine(static_cast<float>(first.x), static_cast<float>(first.y),
                      static_cast<float>(second.x), static_cast<float>(second.y), paint);
    } else if (primitive.kind ==
               core::SnapOverlayPrimitive::Kind::spacing_dimension) {
      const auto second = projection.world_to_physical(primitive.second);
      const float first_x = static_cast<float>(first.x);
      const float first_y = static_cast<float>(first.y);
      const float second_x = static_cast<float>(second.x);
      const float second_y = static_cast<float>(second.y);
      const bool horizontal = std::abs(second_x - first_x) >=
                              std::abs(second_y - first_y);
      canvas.drawLine(first_x, first_y, second_x, second_y, paint);

      const float arrow_length = static_cast<float>(4.0 * device_scale);
      const float arrow_half_width = static_cast<float>(2.0 * device_scale);
      SkPathBuilder arrows;
      if (horizontal) {
        arrows.moveTo(first_x, first_y);
        arrows.lineTo(first_x + arrow_length, first_y - arrow_half_width);
        arrows.lineTo(first_x + arrow_length, first_y + arrow_half_width);
        arrows.close();
        arrows.moveTo(second_x, second_y);
        arrows.lineTo(second_x - arrow_length, second_y - arrow_half_width);
        arrows.lineTo(second_x - arrow_length, second_y + arrow_half_width);
      } else {
        arrows.moveTo(first_x, first_y);
        arrows.lineTo(first_x - arrow_half_width, first_y + arrow_length);
        arrows.lineTo(first_x + arrow_half_width, first_y + arrow_length);
        arrows.close();
        arrows.moveTo(second_x, second_y);
        arrows.lineTo(second_x - arrow_half_width, second_y - arrow_length);
        arrows.lineTo(second_x + arrow_half_width, second_y - arrow_length);
      }
      arrows.close();
      paint.setStyle(SkPaint::kFill_Style);
      canvas.drawPath(arrows.detach(), paint);

      const std::string text = format_snap_measurement(primitive.measurement);
      SkFont font(snap_label_typeface(), static_cast<float>(9.0 * device_scale));
      font.setEdging(SkFont::Edging::kSubpixelAntiAlias);
      font.setSubpixel(true);
      const float text_width = font.measureText(
          text.data(), text.size(), SkTextEncoding::kUTF8);
      SkFontMetrics metrics;
      font.getMetrics(&metrics);
      const float center_x = (first_x + second_x) * 0.5F;
      const float center_y = (first_y + second_y) * 0.5F;
      const float padding_x = static_cast<float>(3.0 * device_scale);
      const float box_height = static_cast<float>(12.0 * device_scale);
      const float box_width = text_width + padding_x * 2.0F;
      const float box_x = center_x - box_width * 0.5F;
      const float box_y = center_y - box_height * 0.5F;
      paint.setColor(SkColorSetARGB(230, 27, 28, 25));
      canvas.drawRect(SkRect::MakeXYWH(box_x, box_y, box_width, box_height), paint);
      paint.setColor(SkColorSetARGB(255, 255, 113, 146));
      const float baseline = box_y +
          (box_height - (metrics.fDescent - metrics.fAscent)) * 0.5F - metrics.fAscent;
      canvas.drawString(text.c_str(), box_x + padding_x, baseline, font, paint);
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setColor(SkColorSetARGB(235, 255, 113, 146));
    }
  }
  const auto label_world = overlay.snapping_label_world
      ? overlay.snapping_label_world : overlay.pointer_world;
  if (!label_world) return;
  // The badge shows three characters. Labels are UTF-8 (the Shift label is
  // "90°"), so cut at a code-point boundary: a byte cut leaves a broken
  // sequence that crashes the text shaper.
  std::string label;
  std::size_t label_characters = 0;
  for (const auto& primitive : overlay.snapping_feedback) {
    if (primitive.label.empty()) continue;
    std::size_t end = 0;
    while (end < primitive.label.size() && label_characters < 3) {
      ++end;
      while (end < primitive.label.size() &&
             (static_cast<unsigned char>(primitive.label[end]) & 0xC0U) == 0x80U) {
        ++end;
      }
      ++label_characters;
    }
    label = primitive.label.substr(0, end);
    break;
  }
  if (label_characters != 3) return;
  auto label_anchor = projection.world_to_physical(*label_world);
  // The label is screen chrome: in a turned view, place and draw it upright in
  // screen pixels inside the visible viewport rather than turning with the art.
  const SkMatrix working_to_device = canvas.getTotalMatrix();
  SkAutoCanvasRestore upright(&canvas, true);
  if (!working_to_device.isIdentity()) {
    const auto screen = working_to_device.mapPoint(
        {static_cast<float>(label_anchor.x), static_cast<float>(label_anchor.y)});
    label_anchor = {screen.x(), screen.y()};
    const auto visible = canvas.getDeviceClipBounds();
    pixel_width = static_cast<std::uint32_t>(std::max(0, visible.right()));
    pixel_height = static_cast<std::uint32_t>(std::max(0, visible.bottom()));
    canvas.resetMatrix();
  }
  const float box_width = static_cast<float>(27.0 * device_scale);
  const float box_height = static_cast<float>(16.0 * device_scale);
  const float x = std::clamp(static_cast<float>(label_anchor.x) - box_width * 0.5F,
                             2.0F, std::max(2.0F, pixel_width - box_width - 2.0F));
  const float below = static_cast<float>(label_anchor.y + 7.0 * device_scale);
  const float above = static_cast<float>(label_anchor.y - 23.0 * device_scale);
  const float y = below + box_height <= static_cast<float>(pixel_height) - 2.0F
      ? below : std::max(2.0F, above);
  paint.setStyle(SkPaint::kFill_Style);
  paint.setAntiAlias(true);
  paint.setColor(SkColorSetARGB(238, 27, 28, 25));
  canvas.drawRoundRect(SkRect::MakeXYWH(x, y, box_width, box_height),
                       static_cast<float>(2.0 * device_scale),
                       static_cast<float>(2.0 * device_scale), paint);
  paint.setColor(SkColorSetARGB(255, 236, 143, 68));
  if (const auto& typeface = snap_label_typeface()) {
    SkFont font(typeface, static_cast<float>(9.0 * device_scale));
    font.setEdging(SkFont::Edging::kSubpixelAntiAlias);
    font.setSubpixel(true);
    const float text_width = font.measureText(
        label.data(), label.size(), SkTextEncoding::kUTF8);
    SkFontMetrics metrics;
    font.getMetrics(&metrics);
    const float baseline = y + (box_height - (metrics.fDescent - metrics.fAscent)) * 0.5F -
        metrics.fAscent;
    canvas.drawString(label.c_str(), x + (box_width - text_width) * 0.5F,
                      baseline, font, paint);
  } else {
    const float unit = static_cast<float>(1.25 * device_scale);
    const float text_width = unit * 11.0F;
    const float text_height = unit * 5.0F;
    draw_snap_label_text(canvas, label, x + (box_width - text_width) * 0.5F,
                         y + (box_height - text_height) * 0.5F, unit, paint);
  }
}

}  // namespace vecto::renderer::detail
