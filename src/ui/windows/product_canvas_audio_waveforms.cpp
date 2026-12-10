#include "product_canvas.hpp"
#include "vecto/core/audio_probe.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QTimer>
#include <algorithm>
#include <set>

namespace vecto::ui::windows {
namespace {
// Screen-constant layout: one column every two pixels, a ribbon up to 14 px either side.
constexpr double kSpacingPixels = 2.0, kHalfHeightPixels = 14.0;
constexpr std::size_t kMaxSamples = 8192;
core::Point along(core::Point point, core::Point normal, double distance) {
  return {point.x + normal.x * distance, point.y + normal.y * distance};
}
}  // namespace

bool ProductCanvas::audio_waveforms_visible() const noexcept { return audio_waveforms_visible_; }

void ProductCanvas::set_audio_waveforms_visible(bool visible) {
  if (audio_waveforms_visible_ == visible) return;
  audio_waveforms_visible_ = visible;
  update_overlays();
}

std::vector<core::AudioProbeSelection> ProductCanvas::visible_audio_probes(bool selected_only) const {
  // The Guides preference adds persistent ribbons, not unselected editing handles.
  const auto& document = editor_.session.displayed_document();
  const auto& selection = editor_.session.selection().ordered;
  const auto is_selected = [&](const core::Uuid& id) { return std::ranges::find(selection, id) != selection.end(); };
  std::vector<core::AudioProbeSelection> result;
  for (const auto& image : document.raster.images()) {
    const auto* board = document.owning_artboard(image.id);
    if (!board || board->id != editor_.session.active_artboard_id() || !canvas_visible(document, image.id)) continue;
    for (const auto& probe : core::audio_probes(document, image.id))
      if (probe.curve && canvas_visible(document, *probe.curve) &&
          ((!selected_only && audio_waveforms_visible_) || is_selected(image.id) || is_selected(*probe.curve)))
        result.push_back({image.id, probe.id});
  }
  return result;
}

void ProductCanvas::append_audio_waveforms(renderer::CanvasOverlay& overlay) const {
  const auto& document = editor_.session.displayed_document();
  const auto& selection = editor_.session.selection().ordered;
  const double scale = current_projection().scale;
  if (!(scale > 0)) return;
  const double spacing = kSpacingPixels / scale, height = kHalfHeightPixels / scale;
  const double frame = editor_.timeline.current_frame();
  std::set<std::string> drawn;
  const auto editable = visible_audio_probes(true);
  bool pending = false;
  for (const auto& probe : visible_audio_probes()) {
    const bool clip_selected = std::ranges::find(selection, probe.owner) != selection.end();
    const auto key = probe.probe.text();
    auto& cache = audio_waveform_caches_[key];
    if (!cache) cache = std::make_shared<core::AudioProbeWaveformCache>();
    drawn.insert(key);
    const auto& waveform = cache->query(document, probe, frame, spacing, kMaxSamples);
    pending |= waveform.peaks_pending;
    const auto first_run = overlay.audio_waveforms.size();
    for (std::size_t i = 0; i < waveform.samples.size(); ++i) {
      const auto& sample = waveform.samples[i];
      if (i == 0 || sample.starts_run) overlay.audio_waveforms.push_back({.selected = clip_selected});
      auto& run = overlay.audio_waveforms.back();
      run.upper.push_back(along(sample.position, sample.normal, sample.maximum * height));
      run.lower.push_back(along(sample.position, sample.normal, sample.minimum * height));
      run.clipped.push_back(sample.clips ? 1 : 0);
      if (waveform.playhead == i)
        run.playhead = std::array{along(sample.position, sample.normal, -1.2 * height),
                                  along(sample.position, sample.normal, 1.2 * height)};
    }
    if (overlay.audio_waveforms.size() == first_run) continue;
    if (waveform.seam && waveform.seam_normal)
      overlay.audio_waveforms[first_run].seam = std::array{along(*waveform.seam, *waveform.seam_normal, -1.2 * height),
                                                           along(*waveform.seam, *waveform.seam_normal, 1.2 * height)};
    if (std::ranges::find(editable, probe) != editable.end()) append_audio_handles(overlay.audio_waveforms[first_run], probe);
  }
  std::erase_if(audio_waveform_caches_, [&](const auto& entry) { return !drawn.contains(entry.first); });
  std::erase_if(audio_arc_caches_, [&](const auto& entry) { return !drawn.contains(entry.first); });
  // Peaks publish from a background pass; repaint once shortly after instead of every frame.
  if (pending && !audio_waveform_retry_) {
    audio_waveform_retry_ = true;
    auto* self = const_cast<ProductCanvas*>(this);
    QTimer::singleShot(250, self, [self] { self->audio_waveform_retry_ = false; self->update_overlays(); });
  }
}
}  // namespace vecto::ui::windows
