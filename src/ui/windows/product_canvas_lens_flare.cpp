#include "product_canvas.hpp"
#include "lens_flare_canvas.hpp"
#include "spectral_light_selection.hpp"
#include "vecto/application/lens_flare_spot_reports.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <algorithm>

namespace vecto::ui::windows {
const core::EvaluatedLensFlare* ProductCanvas::selected_lens_flare(const core::Uuid& effect) const noexcept {
  const auto find = [&](const auto& styles) -> const core::EvaluatedLensFlare* {
    for (const auto& style : styles)
      for (const auto& value : style.effects)
        if (value.effect == effect && value.type == core::EffectType::lens_flare && value.lens_flare_render.data)
          return value.lens_flare_render.data.get();
    return nullptr;
  };
  if (const auto* item = find_selected_item())
    if (const auto* flare = find(item->style_program)) return flare;
  // A Group's or FX Layer's FX run on its paint scope.
  const auto& primary = editor_.session.selection().primary;
  if (!primary) return nullptr;
  for (const auto& scope : editor_.frame.scene().paint_scopes)
    if (scope.owner == *primary)
      if (const auto* flare = find(scope.filters)) return flare;
  return nullptr;
}

void ProductCanvas::append_lens_flare_spots(renderer::CanvasOverlay& overlay, const core::Uuid& effect,
                                            const core::EvaluatedLensFlare& flare) const {
  const auto& spots = *flare.spots;
  const auto& reports = application::LensFlareSpotReports::instance();
  auto report = reports.find(effect, spots.key);
  const bool current = bool(report);
  if (!report) report = reports.latest(effect);
  if (report)
    for (const auto& spot : report->spots)
      overlay.effect_spot_markers.push_back({core::transform_point(flare.artboard_to_world, spot.position),
                                             spot.state != application::LensFlareSpotState::active});
  if (current) return;
  // The report arrives after the GPU has drawn the frame: look again shortly, at most
  // kPolls times per frame and values.
  constexpr int kPolls = 25;
  if (lens_flare_spot_key_ != spots.key) {
    lens_flare_spot_key_ = spots.key;
    lens_flare_spot_polls_ = 0;
  }
  if (lens_flare_spot_polling_ || lens_flare_spot_polls_ >= kPolls) return;
  ++lens_flare_spot_polls_;
  lens_flare_spot_polling_ = true;
  auto* canvas = const_cast<ProductCanvas*>(this);
  QTimer::singleShot(40, canvas, [canvas] {
    canvas->lens_flare_spot_polling_ = false;
    canvas->update_overlays();
  });
}

bool ProductCanvas::select_lens_flare_marker(QPointF point) {
  const auto layout = effect_handle_layout();
  if (layout.count == 0 || layout.effect.type != core::EffectType::lens_flare) return false;
  const auto* flare = selected_lens_flare(layout.effect.id);
  if (!flare) return false;
  const auto guide = lens_flare_canvas_layout(*flare, layout.effect.lens_flare, selected_lens_flare_light(layout.effect.id),
                                              lens_flare_guide_spots(layout.effect.id, *flare));
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  const double tolerance = 9.0 / std::max(projection.scale, 1e-9);
  const auto element = lens_flare_marker_at(guide, world, tolerance);
  if (!element) return false;
  select_effect_component(*this, editor_, layout.effect.id, *element);
  submit_scene_and_overlays();
  changed_();
  return true;
}

std::optional<std::uint64_t> ProductCanvas::selected_lens_flare_light(const core::Uuid& effect) const noexcept {
  if (lens_flare_light_effect_ != effect) return std::nullopt;
  return lens_flare_light_identity_;
}

bool ProductCanvas::select_lens_flare_light(QPointF point) {
  const auto layout = effect_handle_layout();
  if (layout.count == 0 || layout.effect.type != core::EffectType::lens_flare) return false;
  const auto* flare = selected_lens_flare(layout.effect.id);
  if (!flare || flare->lights.empty()) return false;
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  const double tolerance = 9.0 / std::max(projection.scale, 1e-9);
  const auto light = lens_flare_light_at(*flare, layout.effect.lens_flare, lens_flare_guide_spots(layout.effect.id, *flare),
                                         world, tolerance);
  if (!light) return false;
  // Transient view state: which light's guide the canvas shows, never authored.
  lens_flare_light_effect_ = layout.effect.id;
  lens_flare_light_identity_ = *light;
  update_overlays();
  return true;
}
} // namespace vecto::ui::windows
