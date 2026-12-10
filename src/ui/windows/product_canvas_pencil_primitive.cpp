#include "product_canvas.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

void ProductCanvas::preview_pencil_primitives() {
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  for (const auto& value : editor_.pencil.preview_pencil_primitives()) {
    const auto source_world = editor_.session.displayed_document().world_matrix(value.id);
    if (!source_world) continue;
    const auto world = core::compose(*source_world, core::affine_from(value.transform));
    const auto path = core::make_primitive_path(value);
    const auto table = vecto::geometry::build_arc_length_table(path, core::EvaluationQuality::interactive);
    if (table.contours.empty()) continue;
    renderer::PencilPreviewOverlay overlay;
    overlay.closed = table.contours.front().closed;
    constexpr unsigned samples = 128;
    for (unsigned i = 0; i < samples; ++i)
      overlay.points.push_back(core::transform_point(world, vecto::geometry::path_coordinate_at(
          table, 0, double(i) / (samples - !overlay.closed)).point));
    pencil_cleanup_preview_.push_back(std::move(overlay));
    pencil_cleanup_preview_owners_.push_back(value.id);
  }
  submit_scene();
}

void ProductCanvas::apply_pencil_primitives() {
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  const auto result = editor_.pencil.recognize_pencil_primitives();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene_and_overlays();
  changed_();
}

}  // namespace vecto::ui::windows
