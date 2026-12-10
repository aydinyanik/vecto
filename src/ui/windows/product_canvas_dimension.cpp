#include "product_canvas.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {
namespace {
core::CreationMode insertion(Qt::KeyboardModifiers modifiers) {
  if (modifiers.testFlag(Qt::ShiftModifier)) return core::CreationMode::child;
  if (modifiers.testFlag(Qt::AltModifier)) return core::CreationMode::parent;
  if (modifiers.testFlag(Qt::ControlModifier)) return core::CreationMode::sibling;
  return core::CreationMode::selection_aware;
}
core::DimensionIntent preview_dimension(const core::PointAttachment& start, const core::PointAttachment& end,
                                      core::Point pointer, const core::Document& doc, const core::AttachmentGeometry& geometry) {
  core::DimensionIntent result; result.start = start; result.end = end;
  std::string problem;
  if (const auto measure = core::measure_dimension(doc, result, problem, geometry))
    result.offset = (pointer.x - measure->start.x) * measure->normal.x + (pointer.y - measure->start.y) * measure->normal.y;
  return result;
}
}
void ProductCanvas::activate_dimension_tool() {
  activate_move_tool(false);
  dimension_tool_.emplace();
  setCursor(system_cursor(Qt::CrossCursor)); setFocus(Qt::ShortcutFocusReason);
  status_changed_(QStringLiteral("Dimension: click the start point, then the end point. Esc cancels."));
  submit_scene(); changed_();
}
void ProductCanvas::activate_dimension_pick(std::vector<core::Uuid> owners, bool start) {
  activate_dimension_tool();
  dimension_tool_->owners = std::move(owners); dimension_tool_->pick_start = start;
  status_changed_(start ? QStringLiteral("Dimension Start: click a point on the canvas") : QStringLiteral("Dimension End: click a point on the canvas"));
}
bool ProductCanvas::dimension_pointer(QPointF view, bool click, Qt::KeyboardModifiers modifiers) {
  if (!dimension_tool_) return false;
  auto& tool = *dimension_tool_;
  const auto& doc = editor_.session.displayed_document();
  const auto projection = current_projection();
  tool.pointer = projection.view_to_world({view.x(), view.y()});
  if (tool.generation != editor_.evaluation.frame_generation()) {
    tool.candidates.clear();
    std::unordered_set<core::Uuid> seen;
    for (const auto& item : editor_.frame.scene().items) {
      const auto id = item.source.empty() ? item.owner : item.source;
      if (!item.paint_visible || !canvas_visible(doc, id) || !seen.insert(id).second) continue;
      auto controls = core::attachment_points(doc, id, &item);
      tool.candidates.insert(tool.candidates.end(), controls.begin(), controls.end());
    }
    tool.generation = editor_.evaluation.frame_generation();
  }
  tool.hover.reset();
  double nearest = 100.; // Ten logical pixels, independent of zoom and display scale.
  for (const auto& point : tool.candidates) {
    if (tool.start && !tool.end) {
      const auto* start_board = doc.owning_artboard(tool.start->object);
      const auto* point_board = doc.owning_artboard(point.reference.object);
      if (!start_board || !point_board || start_board->id != point_board->id) continue;
    }
    const auto at = projection.world_to_view(point.position);
    const auto distance = (at.x - view.x()) * (at.x - view.x()) + (at.y - view.y()) * (at.y - view.y());
    if (distance < nearest) { nearest = distance; tool.hover = point; }
  }
  if (click && tool.start && tool.end && tool.owners.empty()) {
    const auto dimension = preview_dimension(*tool.start, *tool.end, tool.pointer, doc,
        core::attachment_geometry(editor_.frame.scene().items.view()));
    const auto result = editor_.creation.create_dimension(dimension, insertion(modifiers));
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { activate_move_tool(false); status_changed_(QStringLiteral("Created live Dimension")); }
  } else if (click && tool.hover) {
    if (!tool.owners.empty()) {
      const auto result = editor_.creation.attach_dimension_point(tool.owners, tool.pick_start, tool.hover->reference);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { activate_move_tool(false); status_changed_(QStringLiteral("Dimension attachment updated")); }
    } else if (!tool.start) {
      tool.start = tool.hover->reference;
      status_changed_(QStringLiteral("Dimension: click the end point"));
    } else if (*tool.start != tool.hover->reference) {
      tool.end = tool.hover->reference;
      status_changed_(QStringLiteral("Dimension: position the annotation and click. Shift: child · Alt: wrap · Ctrl: sibling"));
    }
  }
  submit_scene();
  if (click) changed_();
  return true;
}
renderer::CanvasOverlay ProductCanvas::dimension_overlay() const {
  auto overlay = base_canvas_overlay();
  if (!dimension_tool_) return overlay;
  const auto& tool = *dimension_tool_;
  const auto& doc = editor_.session.displayed_document();
  const auto geometry = core::attachment_geometry(editor_.frame.scene().items.view());
  std::string problem;
  if (tool.hover && !tool.end) {
    overlay.rig_joints.push_back({tool.hover->position, false, true});
    overlay.labels.push_back({tool.hover->position, {10, -24}, rig_labels_.image(
        QString::fromStdString(core::attachment_label(doc, tool.hover->reference)), devicePixelRatioF())});
    for (const auto& item : editor_.frame.scene().items) {
      if (item.source != tool.hover->reference.object && item.owner != tool.hover->reference.object) continue;
      const auto b = item.transformed_bounds;
      const std::array<core::Point, 4> corners{{{b.x, b.y}, {b.x + b.width, b.y},
          {b.x + b.width, b.y + b.height}, {b.x, b.y + b.height}}};
      for (std::size_t i = 0; i < 4; ++i) overlay.rig_links.push_back({corners[i], corners[(i + 1) % 4], true});
    }
  }
  if (tool.start) {
    if (const auto start = core::resolve_point_attachment(doc, *tool.start, problem, geometry(tool.start->object))) {
      overlay.rig_joints.push_back({*start, true, false});
      if (!tool.end) overlay.rig_links.push_back({*start, tool.hover ? tool.hover->position : tool.pointer, true});
    }
  }
  if (tool.start && tool.end) {
    const auto dimension = preview_dimension(*tool.start, *tool.end, tool.pointer, doc, geometry);
    if (const auto measured = core::measure_dimension(doc, dimension, problem, geometry)) {
      overlay.rig_links.push_back({measured->start, measured->first, true});
      overlay.rig_links.push_back({measured->first, measured->last, true});
      overlay.rig_links.push_back({measured->end, measured->last, true});
      overlay.rig_joints.push_back({measured->end, true, false});
      overlay.labels.push_back({{(measured->first.x + measured->last.x) / 2, (measured->first.y + measured->last.y) / 2},
          {8, -24}, rig_labels_.image(QString::fromStdString(measured->label), devicePixelRatioF())});
    }
  }
  return overlay;
}
}
