#include "skia_audio_waveform_overlay.hpp"
#include "canvas_background_palette.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

namespace vecto::renderer {
void draw_audio_waveforms(SkCanvas& canvas, const std::vector<AudioWaveformOverlay>& waveforms,
    const core::CanvasProjection& projection, const CanvasBackgroundPalette& palette, double device_scale) {
  const auto at = [&](core::Point world) {
    const auto point = projection.world_to_physical(world);
    return SkPoint::Make(static_cast<float>(point.x), static_cast<float>(point.y));
  };
  for (const auto& waveform : waveforms) {
    if (waveform.upper.size() >= 2 && waveform.upper.size() == waveform.lower.size()) {
      // One filled ribbon: the upper edge forward, the lower edge back.
      SkPathBuilder ribbon;
      ribbon.moveTo(at(waveform.upper.front()));
      for (std::size_t i = 1; i < waveform.upper.size(); ++i) ribbon.lineTo(at(waveform.upper[i]));
      for (std::size_t i = waveform.lower.size(); i-- > 0;) ribbon.lineTo(at(waveform.lower[i]));
      ribbon.close();
      const auto path = ribbon.detach();
      SkPaint fill;
      fill.setAntiAlias(true);
      fill.setColor4f(sk_color(waveform.selected ? palette.audio_waveform_selected : palette.audio_waveform));
      canvas.drawPath(path, fill);
      // A thin contrast edge keeps the ribbon readable over artwork of the same hue.
      SkPaint edge;
      edge.setAntiAlias(true);
      edge.setStyle(SkPaint::kStroke_Style);
      edge.setStrokeWidth(static_cast<float>(1.0 * device_scale));
      edge.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(path, edge);
      // Clipped stretches: the ribbon between clipped samples in the warning colour.
      if (waveform.clipped.size() == waveform.upper.size()) {
        SkPaint clip;
        clip.setAntiAlias(true);
        clip.setColor4f(sk_color(palette.audio_clip));
        for (std::size_t i = 0; i + 1 < waveform.upper.size(); ++i) {
          if (!waveform.clipped[i] && !waveform.clipped[i + 1]) continue;
          SkPathBuilder quad;
          quad.moveTo(at(waveform.upper[i])); quad.lineTo(at(waveform.upper[i + 1]));
          quad.lineTo(at(waveform.lower[i + 1])); quad.lineTo(at(waveform.lower[i])); quad.close();
          canvas.drawPath(quad.detach(), clip);
        }
      }
    }
    SkPaint line;
    line.setAntiAlias(true);
    line.setStyle(SkPaint::kStroke_Style);
    line.setStrokeCap(SkPaint::kRound_Cap);
    if (waveform.seam) {
      line.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      line.setColor4f(sk_color(palette.audio_seam));
      canvas.drawLine(at((*waveform.seam)[0]), at((*waveform.seam)[1]), line);
    }
    if (waveform.playhead) {
      line.setStrokeWidth(static_cast<float>(2.0 * device_scale));
      line.setColor4f(sk_color(palette.audio_playhead));
      canvas.drawLine(at((*waveform.playhead)[0]), at((*waveform.playhead)[1]), line);
    }
    for (const auto& handle : waveform.handles) {
      const auto center = at(handle.position);
      const auto r = static_cast<float>((handle.kind == 2 ? 6.0 : 5.0) * device_scale);
      SkPathBuilder shape;
      if (handle.kind == 2) {
        shape.moveTo(center.x(), center.y() - r); shape.lineTo(center.x() + r, center.y());
        shape.lineTo(center.x(), center.y() + r); shape.lineTo(center.x() - r, center.y()); shape.close();
      } else {
        shape.addCircle(center.x(), center.y(), r);
      }
      const auto path = shape.detach();
      SkPaint fill;
      fill.setAntiAlias(true);
      fill.setColor4f(sk_color(handle.active ? palette.audio_playhead : palette.audio_handle));
      canvas.drawPath(path, fill);
      SkPaint edge;
      edge.setAntiAlias(true);
      edge.setStyle(SkPaint::kStroke_Style);
      edge.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      edge.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(path, edge);
    }
  }
}
}  // namespace vecto::renderer
