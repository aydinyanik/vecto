// Edit › Resize Artboard: fits an artboard to objects, using the box the canvas draws
// around them at the current frame.
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::core {
namespace {

// Removes floating-point noise, so footage gives exactly 1920 rather than 1920.0000000001.
double without_noise(double value) {
  const double whole = std::round(value);
  return std::abs(value - whole) < 1.0e-6 ? whole : value;
}

bool under_any(const Document& document, const Uuid& node, const std::vector<Uuid>& roots) {
  std::optional<Uuid> cursor{node};
  while (cursor) {
    if (std::ranges::find(roots, *cursor) != roots.end()) return true;
    cursor = document.parent_of(*cursor);
  }
  return false;
}

// Guides do not reach output, so they do not widen the page.
bool under_guide(const Document& document, const Uuid& node) {
  std::optional<Uuid> cursor{node};
  while (cursor) {
    const auto* object = document.object_of(*cursor);
    if (object && object->guide) return true;
    cursor = document.parent_of(*cursor);
  }
  return false;
}

// The box of the matching draw items, in the artboard's own space.
template <class Matches>
std::optional<Rect> items_box(const EvaluatedScene& scene, const Uuid& board, const AffineTransform& from_canvas,
                              const Matches& matches) {
  std::optional<Rect> box;
  for (const auto& item : scene.items) {
    if (!item.paint_visible || item.artboard_owner != board || !matches(item)) continue;
    const auto& bounds = item.transformed_bounds;
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) || !std::isfinite(bounds.width) ||
        !std::isfinite(bounds.height) || (bounds.width <= 0.0 && bounds.height <= 0.0)) continue;
    const auto on_page = transformed_bounds(bounds, from_canvas);
    box = box ? united(*box, on_page) : on_page;
  }
  return box;
}

}  // namespace

ActionResult ArtboardCommands::fit_artboard(const Uuid& id, const std::vector<Uuid>& objects) {
  const auto& session = editor_.session_;
  if (!session.document_open || session.transaction || session.text_edit) return {false, "Finish the current edit first"};
  const auto& document = session.document;
  const auto* board = document.find_artboard(id);
  if (!board) return {false, "The artboard does not exist"};
  if (board->locks.contains(LockScope::full_branch)) return {false, "The artboard is locked"};
  const auto from_canvas = inverse(affine_from(board->transform));
  if (!from_canvas) return {false, "The artboard has no usable transform"};

  const auto& scene = editor_.frame.scene();
  std::optional<Rect> box;
  if (objects.empty()) {
    box = items_box(scene, id, *from_canvas, [&](const DrawItem& item) { return !under_guide(document, item.owner); });
  } else {
    const auto roots = document.hierarchy_roots(objects);
    box = items_box(scene, id, *from_canvas, [&](const DrawItem& item) {
      return under_any(document, item.owner, roots) || std::ranges::any_of(item.modifiers, [&](const Uuid& modifier) {
        return std::ranges::find(roots, modifier) != roots.end();
      });
    });
    // Same fallback as the canvas box: nested procedural sources emit no output of their own.
    if (!box) box = items_box(scene, id, *from_canvas, [&](const DrawItem& item) {
      return std::ranges::find(roots, item.source) != roots.end();
    });
  }
  if (!box) return {false, "Nothing visible to fit at this frame"};

  const Rect page{without_noise(box->x), without_noise(box->y), without_noise(box->width), without_noise(box->height)};
  if (page.width <= 0.0 || page.height <= 0.0) return {false, "The objects have no area to fit"};
  if (page.width > kArtboardMaximumSize || page.height > kArtboardMaximumSize)
    return {false, "The objects are too large for an artboard"};
  if (page.x == 0.0 && page.y == 0.0 && page.width == board->width && page.height == board->height)
    return {true, "The artboard already fits"};
  if (!valid_artboard_settings(board->settings, page.width, page.height))
    return {false, "The artboard's margins do not fit that size"};
  return editor_.structural_action(objects.empty() ? "Resize Artboard to All" : "Resize Artboard to Selected", [&] {
    return editor_.session_.document.fit_artboard(id, page);
  });
}

ActionResult ArtboardCommands::fit_artboard_to_selection() {
  const auto& document = editor_.session_.document;
  const auto& selected = editor_.session_.selection.ordered;
  if (selected.empty()) return {false, "Select objects to fit the artboard to"};
  const auto* board = document.owning_artboard(selected.front());
  if (!board) return {false, "The selection has no artboard"};
  for (const auto& id : selected)
    if (document.owning_artboard(id) != board) return {false, "Select objects on one artboard"};
  return fit_artboard(board->id, selected);
}

ActionResult ArtboardCommands::fit_artboard_to_all() {
  return fit_artboard(editor_.session_.active_artboard_id, {});
}

}  // namespace vecto::core
