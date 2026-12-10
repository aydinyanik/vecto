#include "vecto/core/evaluator.hpp"
#include <algorithm>

namespace vecto::core {
void RectangleEvaluator::bind_image_trace_history(const Document& document,const Uuid& artboard,
    std::vector<DrawItem>& sources) {
  if (std::ranges::none_of(sources,[](const auto& source) {
        for (const auto& style:source.style_program) for (const auto& effect:style.effects)
          if (effect.enabled && ((effect.type==EffectType::color_simplify && effect.color_simplify.temporal_stability>0) ||
              (effect.type==EffectType::ink_lines && effect.ink_lines.temporal_stability>0) ||
              effect.type==EffectType::deflicker ||
              (effect.type==EffectType::nan_cleanup && effect.nan_cleanup.method==NanCleanupMethod::frames) ||
              (effect.type==EffectType::edge_smoothing && effect.edge_smoothing.temporal_stability>0 &&
               edge_smoothing_parameter_applies(effect.edge_smoothing, "edge_smoothing.temporal_stability")))) return true;
        return false;
      })) return;
  // Trace consumes its children before the final scene history pass. Bind the
  // same immutable pre-FX samples here, with Image Trace bypassed in captures
  // so generated vector output cannot hide its image source or recurse.
  RectangleEvaluator capture;
  capture.image_trace_source_capture_=true;
  capture.image_pixels_=image_pixels_; capture.sound_audio_=sound_audio_;
  capture.appearance_probe_renderer_=appearance_probe_renderer_;
  capture.output_fonts_=output_fonts_; capture.available_font_families_=available_font_families_;
  capture.font_environment_generation_=font_environment_generation_;
  capture.animation_document_=animation_document_; capture.context_=context_;
  capture.quality_=quality_; capture.view_scale_=view_scale_;
  for (const auto& source:sources) {
    capture.scene_.items.push_back(source);
    // Consumed children are hidden in the main paint program, but remain the
    // visible inputs of this isolated raster preparation pass.
    capture.scene_.items.back().paint_visible=true;
  }
  EvaluationResult result;
  capture.bind_echo_history(document,trim_frame_,artboard,result);
  for (std::size_t i=0;i<sources.size();++i) {
    const bool visible=sources[i].paint_visible;
    sources[i]=std::move(capture.scene_.items[i]); sources[i].paint_visible=visible;
  }
}
}
