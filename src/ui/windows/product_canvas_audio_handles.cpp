#include "product_canvas.hpp"
#include "edit_gesture.hpp"
#include "vecto/core/audio_probe.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtGui/QMouseEvent>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
// Dragging a Start, End or Offset handle along the probe's curve: one undoable gesture of
// ordinary authored edits (Auto Key and active tracks apply as for the Curve Probes tab).
struct ProductCanvas::AudioHandleDrag final {
  core::AudioProbeSelection probe;
  std::uint8_t kind{};
  double previous_arc{};
  std::unique_ptr<EditGesture> gesture;
};

namespace {
constexpr double kHandleHitPixels = 9.0;
constexpr std::array<const char*, 3> kHandleMembers{"start", "end", "offset"};
}  // namespace

core::AudioProbeArcCache& ProductCanvas::audio_arc_cache(const core::AudioProbeSelection& probe) const {
  auto& cache = audio_arc_caches_[probe.probe.text()];
  if (!cache) cache = std::make_shared<core::AudioProbeArcCache>();
  return *cache;
}

void ProductCanvas::append_audio_handles(renderer::AudioWaveformOverlay& first_run, const core::AudioProbeSelection& probe) const {
  const auto& document = editor_.session.displayed_document();
  const double frame = editor_.timeline.current_frame();
  auto& cache = audio_arc_cache(probe);
  const auto arcs = cache.handles(document, probe, frame);
  if (!arcs.valid) return;
  const std::array values{arcs.start, arcs.end, arcs.offset};
  for (std::uint8_t kind = 0; kind < 3; ++kind) {
    const auto point = cache.point(document, probe, frame, values[kind]);
    if (!point.valid) continue;
    const bool active = audio_handle_drag_ && audio_handle_drag_->probe == probe && audio_handle_drag_->kind == kind;
    first_run.handles.push_back({point.position, kind, active});
  }
}

bool ProductCanvas::audio_handle_press(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || audio_handle_drag_ || editor_.session.transaction_active()) return false;
  const auto& document = editor_.session.displayed_document();
  const double frame = editor_.timeline.current_frame();
  const auto projection = current_projection();
  const core::Point view{event->position().x(), event->position().y()};
  std::optional<std::pair<core::AudioProbeSelection, std::uint8_t>> hit;
  double best = kHandleHitPixels, arc{};
  for (const auto& probe : visible_audio_probes(true)) {
    auto& cache = audio_arc_cache(probe);
    const auto arcs = cache.handles(document, probe, frame);
    if (!arcs.valid) continue;
    const std::array values{arcs.start, arcs.end, arcs.offset};
    for (std::uint8_t kind = 0; kind < 3; ++kind) {
      const auto point = cache.point(document, probe, frame, values[kind]);
      if (!point.valid) continue;
      const auto at = projection.world_to_view(point.position);
      const double distance = std::hypot(at.x - view.x, at.y - view.y);
      if (distance <= best) { best = distance; hit = {probe, kind}; arc = values[kind]; }
    }
  }
  if (!hit) return false;
  auto drag = std::make_shared<AudioHandleDrag>();
  drag->probe = hit->first; drag->kind = hit->second; drag->previous_arc = arc;
  drag->gesture = std::make_unique<EditGesture>(editor_, [this](QString message) { if (failed_) failed_(message); },
                                               [this](const core::ActionResult& result) {
                                                 if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
                                               });
  if (!drag->gesture->begin("Move Curve Probe Handle")) return false;
  audio_handle_drag_ = std::move(drag);
  update_overlays();
  event->accept();
  return true;
}

bool ProductCanvas::audio_handle_move(QPointF view) {
  if (!audio_handle_drag_) return false;
  auto& drag = *audio_handle_drag_;
  const auto& document = editor_.session.displayed_document();
  const double frame = editor_.timeline.current_frame();
  auto& cache = audio_arc_cache(drag.probe);
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto nearest = cache.nearest(document, drag.probe, frame, world, drag.previous_arc);
  const auto arcs = cache.handles(document, drag.probe, frame);
  if (!nearest.valid || !arcs.valid) return true;
  drag.previous_arc = nearest.normalized_arc;
  // Start and End are stored relative to Offset; Offset keeps counting laps past the seam.
  double value = drag.kind == 2 ? nearest.normalized_arc : nearest.normalized_arc - arcs.offset;
  if (drag.kind != 2) {
    if (arcs.closed) value -= std::floor(value);
    value = std::clamp(value, 0.0, 1.0);
  }
  const core::AnimationPropertyAddress address{drag.probe.owner, core::audio_probe_address(drag.probe.probe, kHandleMembers[drag.kind])};
  (void)drag.gesture->check(editor_.images.edit_audio_fx({address}, value, true));
  submit_scene();
  if (changed_) changed_();  // the Curve Probes tab follows the drag
  return true;
}

bool ProductCanvas::audio_handle_release() {
  if (!audio_handle_drag_) return false;
  const auto drag = std::exchange(audio_handle_drag_, nullptr);
  if (*drag->gesture) drag->gesture->commit();
  update_overlays();
  if (changed_) changed_();
  return true;
}
}  // namespace vecto::ui::windows
