#include "vecto/core/editor_core.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/primitive_fit.hpp"

#include <algorithm>
#include <type_traits>

namespace vecto::core {
namespace {
std::optional<PrimitiveIntent> recognize(const Document& document, const PathIntent& path) {
  if (path.contours.size() != 1 || path.contours.front().anchors.size() > 4096) return {};
  const auto canonical = make_editable_path(path);
  const auto table = geometry::build_arc_length_table(canonical, EvaluationQuality::interactive);
  if (table.contours.size() != 1 || table.contours.front().length < 1e-6) return {};
  const bool closed = path.contours.front().closed;
  std::array<Point, 128> points;
  for (std::size_t i = 0; i < points.size(); ++i)
    points[i] = geometry::path_coordinate_at(table, 0, double(i) / (points.size() - !closed)).point;
  const auto fit = geometry::fit_primitive(points, closed);
  if (!fit) return {};
  const auto initialize = [&](auto& value) {
    static_cast<VectoObjectIntent&>(value) = static_cast<const VectoObjectIntent&>(path);
    value.transform = {};
    value.transform.position = fit->center;
    value.transform.rotation = fit->rotation;
    value.width = fit->width;
    value.height = fit->height;
  };
  PrimitiveIntent primitive;
  initialize(primitive);
  // The owner's existing appearance stack carries over, including stroke-only drawings.
  primitive.radius = fit->radius;
  primitive.point_count = fit->sides;
  switch (fit->kind) {
    case geometry::FittedPrimitiveKind::ellipse: primitive.kind = PrimitiveKind::circle; break;
    case geometry::FittedPrimitiveKind::line:
      // A Line is drawn by its stroke.
      primitive.kind = PrimitiveKind::line;
      if (!base_stroke_entry(document, path.id)) return {};
      break;
    case geometry::FittedPrimitiveKind::polygon: primitive.kind = PrimitiveKind::polygon; break;
    case geometry::FittedPrimitiveKind::capsule:
      primitive.kind = PrimitiveKind::capsule;
      primitive.corner_radius = std::min(fit->width, fit->height) / 2;
      break;
    case geometry::FittedPrimitiveKind::rectangle: primitive.kind = PrimitiveKind::rectangle; break;
  }
  return primitive;
}
}  // namespace

std::vector<PrimitiveIntent> PencilCommands::preview_pencil_primitives() const {
  std::vector<PrimitiveIntent> result;
  if (editor_.session_.transaction) return result;
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* path = editor_.session_.document.find_path(id);
    if (!path || editor_.session_.document.effective_lock(id, LockScope::transform) ||
        editor_.session_.document.effective_lock(id, LockScope::hierarchy)) continue;
    if (auto candidate = recognize(editor_.session_.document, *path)) result.push_back(std::move(*candidate));
  }
  return result;
}

ActionResult PencilCommands::recognize_pencil_primitives() {
  if (editor_.session_.transaction) return {false, "Finish the active edit before recognizing shapes"};
  auto replacements = preview_pencil_primitives();
  if (replacements.empty()) return {false, "No suitable primitive matches the selected curves"};
  auto candidate = editor_.session_.document;
  for (auto& replacement : replacements) {
    const auto owner = replacement.id;
    if (!candidate.replace_path_with_primitive(owner, std::move(replacement)))
      return {false, "The selected curves could not be replaced"};
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.path_components.clear();
  editor_.session_.primary_path_component.reset();
  editor_.evaluate();
  editor_.push_history("Recognize Shapes", before);
  return {true, {}};
}
}  // namespace vecto::core
