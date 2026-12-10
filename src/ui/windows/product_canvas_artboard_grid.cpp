// Dragging artboards to another place in the artboard grid (artboard_grid.hpp): with
// artboard rows selected in the Object Manager, a drag that starts inside one of those
// artboards previews the new order and moves them there on release.
#include "product_canvas.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_grid.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QApplication>

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {

bool contains(const core::ArtboardIntent& board, core::Point world) {
  const auto local = core::inverse_transformed_point(world, board.transform);
  return local && local->x >= 0.0 && local->x <= board.width && local->y >= 0.0 && local->y <= board.height;
}

// The artboard order with `moved` (in list order) inserted at `index` of the rest.
std::vector<const core::ArtboardIntent*> reordered(const core::Document& document,
                                                   const std::vector<core::Uuid>& moved, std::size_t index) {
  std::vector<const core::ArtboardIntent*> rest, block;
  for (const auto& board : document.artboards())
    (std::ranges::find(moved, board.id) != moved.end() ? block : rest).push_back(&board);
  rest.insert(rest.begin() + std::ptrdiff_t(std::min(index, rest.size())), block.begin(), block.end());
  return rest;
}

std::vector<core::Point> grid_of(const core::Document& document,
                                 const std::vector<const core::ArtboardIntent*>& order) {
  std::vector<core::ArtboardGridCell> cells;
  for (const auto* board : order) cells.push_back({board->width, board->height});
  return core::artboard_grid_positions(cells, document.artboard_columns(),
                                       document.artboards().front().transform.position);
}

}  // namespace

bool ProductCanvas::begin_artboard_grid_drag(QMouseEvent* event, core::Point world,
                                             const std::optional<core::Uuid>& hit) {
  if (event->button() != Qt::LeftButton || event->modifiers() != Qt::NoModifier || !selected_artboards) return false;
  const auto selected = selected_artboards();
  if (selected.empty()) return false;
  const auto& document = editor_.session.document();
  const core::ArtboardIntent* pressed = nullptr;
  for (const auto& board : document.artboards())
    if (std::ranges::find(selected, board.id) != selected.end() && contains(board, world)) pressed = &board;
  if (!pressed) return false;
  artboard_grid_drag_ = ArtboardGridDrag{selected, pressed->id, event->position(),
      {world.x - pressed->transform.position.x, world.y - pressed->transform.position.y}, hit};
  grabMouse();
  event->accept();
  return true;
}

std::size_t ProductCanvas::artboard_grid_target(core::Point world) const {
  const auto& drag = *artboard_grid_drag_;
  const auto& document = editor_.session.document();
  // Where the pressed artboard's corner would be, and the grid place that puts it nearest.
  const core::Point corner{world.x - drag.grab.x, world.y - drag.grab.y};
  const auto rest = document.artboards().size() - drag.ids.size();
  std::size_t best = 0;
  double nearest = std::numeric_limits<double>::infinity();
  for (std::size_t index = 0; index <= rest; ++index) {
    const auto order = reordered(document, drag.ids, index);
    const auto positions = grid_of(document, order);
    for (std::size_t i = 0; i < order.size(); ++i) {
      if (order[i]->id != drag.pressed) continue;
      const double distance = std::hypot(positions[i].x - corner.x, positions[i].y - corner.y);
      if (distance < nearest) { nearest = distance; best = index; }
    }
  }
  return best;
}

bool ProductCanvas::artboard_grid_drag_move(QPointF view) {
  if (!artboard_grid_drag_) return false;
  auto& drag = *artboard_grid_drag_;
  if (!drag.moved && (view - drag.press).manhattanLength() < QApplication::startDragDistance()) return true;
  drag.moved = true;
  drag.index = artboard_grid_target(world_point_for_view(view));
  update_overlays();
  return true;
}

bool ProductCanvas::artboard_grid_drag_release() {
  if (!artboard_grid_drag_) return false;
  const auto drag = *std::exchange(artboard_grid_drag_, std::nullopt);
  releaseMouse();
  core::ActionResult result{true, {}};
  if (drag.moved) {
    result = editor_.artboards.move_artboards(drag.ids, drag.index);
  } else if (drag.click) {
    // A click keeps its ordinary meaning: it selects what is under the pointer.
    result = editor_.session.select(*drag.click, core::SelectionGesture::replace);
    const auto* owner = editor_.session.document().owning_artboard(*drag.click);
    if (result.ok && owner) result = editor_.artboards.activate_artboard(owner->id);
  } else {
    result = editor_.artboards.activate_artboard(drag.pressed);
  }
  if (!result.ok && status_changed_) status_changed_(QString::fromStdString(result.message));
  submit_scene();
  update_overlays();
  if (changed_) changed_();
  return true;
}

void ProductCanvas::cancel_artboard_grid_drag() {
  if (!artboard_grid_drag_) return;
  artboard_grid_drag_.reset();
  releaseMouse();
  update_overlays();
}

void ProductCanvas::append_artboard_grid_overlay(renderer::CanvasOverlay& overlay) const {
  if (!selected_artboards) return;
  const auto& document = editor_.session.document();
  const auto selected = artboard_grid_drag_ ? artboard_grid_drag_->ids : selected_artboards();
  if (selected.empty()) return;
  const auto accent = theme_color(QColor("#E8A468"));
  const auto neutral = theme_color(QColor("#8A8C86"));
  const auto color = [](const QColor& from, double alpha) {
    return core::Color{from.redF(), from.greenF(), from.blueF(), alpha};
  };
  const auto outline = [&](core::Point at, double width, double height, core::Color tone) {
    const std::array<core::Point, 4> corners{at, core::Point{at.x + width, at.y},
        core::Point{at.x + width, at.y + height}, core::Point{at.x, at.y + height}};
    for (std::size_t i = 0; i < corners.size(); ++i)
      overlay.perspective_guides.push_back({corners[i], corners[(i + 1) % corners.size()], tone});
  };
  if (!artboard_grid_drag_ || !artboard_grid_drag_->moved) {
    for (const auto& board : document.artboards())
      if (std::ranges::find(selected, board.id) != selected.end())
        outline(board.transform.position, board.width, board.height, color(accent, 1.0));
    return;
  }
  // The grid after the drop: every artboard's new place, the moved ones highlighted.
  const auto order = reordered(document, selected, artboard_grid_drag_->index);
  const auto positions = grid_of(document, order);
  for (std::size_t i = 0; i < order.size(); ++i) {
    const bool moved = std::ranges::find(selected, order[i]->id) != selected.end();
    outline(positions[i], order[i]->width, order[i]->height, moved ? color(accent, 1.0) : color(neutral, 0.8));
  }
}

}  // namespace vecto::ui::windows
