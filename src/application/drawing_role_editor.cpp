#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
std::vector<std::pair<Uuid, std::vector<Uuid>>> DrawingLayerCommands::drawing_targets() const {
  std::vector<std::pair<Uuid, std::vector<Uuid>>> targets;
  const auto add = [&](const Uuid& layer, const Uuid& drawing) {
    if (drawing.text().empty()) return;
    auto found = std::ranges::find(targets, layer, &std::pair<Uuid, std::vector<Uuid>>::first);
    if (found == targets.end()) found = targets.insert(targets.end(), {layer, {}});
    if (std::ranges::find(found->second, drawing) == found->second.end()) found->second.push_back(drawing);
  };
  for (const auto& ref : editor_.timeline_.timeline_selection.exposures)
    if (const auto sheet = drawing_sheet_for_edit(editor_.session_.document, ref.layer)) add(ref.layer, exposed_drawing(*sheet, ref.start));
  if (targets.empty())
    for (const auto& layer : selected_drawing_layers())
      if (const auto sheet = drawing_sheet_for_edit(editor_.session_.document, layer)) add(layer, exposed_drawing(*sheet, editor_.timeline_.current_frame));
  return targets;
}

ActionResult DrawingLayerCommands::set_drawing_role(DrawingRole role) {
  if (std::uint8_t(role) >= kDrawingRoleCount) return {false, "Unknown drawing role"};
  const auto targets = drawing_targets();
  if (targets.empty()) return {false, "Select exposures, or a Drawing Layer with a drawing at this frame"};
  std::vector<Uuid> layers;
  for (const auto& [layer, drawings] : targets) layers.push_back(layer);
  return edit_drawing_layers("Drawing Role", [&](Document& candidate, const Uuid& layer) {
    auto sheet = *drawing_sheet_for_edit(candidate, layer);
    for (const auto& drawing : std::ranges::find(targets, layer, &std::pair<Uuid, std::vector<Uuid>>::first)->second)
      core::set_drawing_role(sheet, drawing, role);
    return candidate.set_drawing_sheet(layer, std::move(sheet));
  }, std::move(layers));
}

ActionResult DrawingLayerCommands::set_drawing_layer_onion(bool enabled) {
  return edit_drawing_layers(enabled ? "Show Layer Onion Skin" : "Hide Layer Onion Skin",
      [&](Document& candidate, const Uuid& layer) {
        auto sheet = *drawing_sheet_for_edit(candidate, layer);
        sheet.onion = enabled;
        return candidate.set_drawing_sheet(layer, std::move(sheet));
      });
}

ActionResult DrawingLayerCommands::pin_drawings(bool pin) {
  auto settings = editor_.tools_.drawing_session;
  if (!pin && drawing_targets().empty()) settings.pinned.clear();  // Unpin All
  for (const auto& [layer, drawings] : drawing_targets())
    for (const auto& drawing : drawings) {
      std::erase(settings.pinned, drawing);
      if (pin) settings.pinned.push_back(drawing);
    }
  if (settings.pinned.size() > kMaximumPinnedDrawings) return {false, "Pin at most 32 drawings"};
  if (pin) settings.onion = true;
  return set_drawing_session(settings);
}

void DrawingLayerCommands::set_onion_trace(std::vector<std::pair<Uuid, AffineTransform>> offsets) {
  std::erase_if(offsets, [](const auto& entry) { return entry.second == AffineTransform{}; });
  editor_.timeline_.onion_trace = std::move(offsets);
  editor_.evaluation_.evaluator().set_onion_trace(editor_.timeline_.onion_trace);
}

std::vector<Uuid> DrawingLayerCommands::trace_ghost_targets() const {
  using Trace = DrawingSessionSettings::TraceGhosts;
  std::vector<Uuid> targets;
  for (const auto& ghost : editor_.evaluation_.evaluator().scene().onion_ghosts) {
    const auto choice = editor_.tools_.drawing_session.trace_ghosts;
    const bool wanted = choice == Trace::all || (choice == Trace::pinned && ghost.pinned) ||
        (!ghost.pinned && (choice == Trace::previous ? ghost.previous : choice == Trace::next && !ghost.previous));
    if (wanted && std::ranges::find(targets, ghost.drawing) == targets.end()) targets.push_back(ghost.drawing);
  }
  return targets;
}

std::optional<Point> DrawingLayerCommands::trace_ghost_pivot(const std::vector<Uuid>& targets) const {
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  for (const auto& ghost : editor_.evaluation_.evaluator().scene().onion_ghosts) {
    if (std::ranges::find(targets, ghost.drawing) == targets.end()) continue;
    for (const auto& item : ghost.items) {
      const auto& v = item.visual_bounds;
      for (const auto corner : {Point{v.x, v.y}, Point{v.x + v.width, v.y}, Point{v.x, v.y + v.height},
                                Point{v.x + v.width, v.y + v.height}}) {
        const auto p = transform_point(ghost.trace, corner);
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
      }
    }
  }
  if (!(x0 <= x1 && y0 <= y1)) return std::nullopt;
  return Point{(x0 + x1) / 2, (y0 + y1) / 2};
}

bool DrawingLayerCommands::flip_trace_ghosts() {
  const auto targets = trace_ghost_targets();
  const auto pivot = trace_ghost_pivot(targets);
  if (!pivot) return false;
  const AffineTransform mirror{-1, 0, 0, 1, 2 * pivot->x, 0};
  auto offsets = editor_.timeline_.onion_trace;
  for (const auto& drawing : targets) {
    auto found = std::ranges::find(offsets, drawing, &std::pair<Uuid, AffineTransform>::first);
    if (found == offsets.end()) found = offsets.insert(offsets.end(), {drawing, AffineTransform{}});
    found->second = compose(mirror, found->second);
  }
  set_onion_trace(std::move(offsets));
  return true;
}

}  // namespace vecto::core
