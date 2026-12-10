#pragma once
#include "audio_waveform_overlay.hpp"
#include <vector>
class SkCanvas;
namespace vecto::core { struct CanvasProjection; }
namespace vecto::renderer {
struct CanvasBackgroundPalette;
void draw_audio_waveforms(SkCanvas&, const std::vector<AudioWaveformOverlay>&, const core::CanvasProjection&,
    const CanvasBackgroundPalette&, double device_scale);
}
