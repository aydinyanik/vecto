#include "transform_handle_widget.hpp"

namespace vecto::ui::windows {

SelectionQuad NativeSelectionOverlay::quad_from_rect(QRect box) {
  return {{{static_cast<qreal>(box.left()), static_cast<qreal>(box.top())},
           {static_cast<qreal>(box.right()), static_cast<qreal>(box.top())},
           {static_cast<qreal>(box.right()), static_cast<qreal>(box.bottom())},
           {static_cast<qreal>(box.left()), static_cast<qreal>(box.bottom())}}};
}

void NativeSelectionOverlay::set_selection(SelectionQuad quad, bool with_rotation_stem) {
  selection_ = quad;
  rotation_stem_ = with_rotation_stem;
}

void NativeSelectionOverlay::set_selection(QRect box, bool with_rotation_stem) {
  set_selection(quad_from_rect(box), with_rotation_stem);
}

void NativeSelectionOverlay::set_overlay_visible(bool visible) {
  visible_ = visible;
  set_selection(selection_, rotation_stem_);
}

void NativeSelectionOverlay::raise_segments() {}

QRect NativeSelectionOverlay::selection_geometry() const noexcept {
QPolygonF polygon;
for (const QPointF point : selection_) polygon << point;
return polygon.boundingRect().toAlignedRect();
}

const SelectionQuad& NativeSelectionOverlay::selection_quad() const noexcept { return selection_; }

bool NativeSelectionOverlay::overlay_visible() const noexcept { return visible_; }

}  // namespace vecto::ui::windows
