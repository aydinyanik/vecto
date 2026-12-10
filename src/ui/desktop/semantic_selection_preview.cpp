#include "semantic_selection_preview.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/hierarchy_tree.hpp"
#include "../windows/hierarchy_model.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "../windows/ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <unordered_map>

namespace vecto_desktop {
using namespace vecto::core;
using namespace vecto::ui::windows;
std::vector<SemanticObjectBounds> semantic_selection_bounds(EditorServices& editor, const Document& doc,
                                                          std::vector<SemanticAppearanceSource>& sources) {
  std::unordered_map<Uuid, Rect> boxes;
  std::unordered_map<Uuid, std::unordered_set<Uuid>> seen_sources;
  const auto source = [&](const Uuid& owner, const Uuid& id) {
    if (owner != id && doc.contains_node(owner) && doc.contains_node(id) && seen_sources[owner].insert(id).second)
      sources.push_back({owner, id});
  };
  const auto add = [&](Uuid id, const Rect& rect) {
    if (!doc.contains_node(id) || rect.empty()) return;
    for (;;) {
      const auto [it, inserted] = boxes.try_emplace(id, rect);
      if (!inserted) it->second = united(it->second, rect);
      const auto parent = doc.parent_of(id);
      if (!parent) break;
      id = *parent;
    }
  };
  const auto& scene = editor.frame.scene();
  for (const auto& item : scene.items) {
    if (!item.paint_visible) continue;
    add(item.owner, item.visual_bounds);
    const auto owner = editor.evaluation.canvas_selection_owner(item);
    if (owner != item.owner) add(owner, item.visual_bounds);
    source(owner, item.owner);
    source(owner, item.source);
    for (const auto& layer : item.appearance_layers) source(owner, layer.source);
  }
  for (const auto& proxy : scene.manipulation_proxies)
    if (!boxes.contains(proxy.owner)) add(proxy.owner, transformed_bounds(proxy.local_bounds, proxy.world_matrix));
  for (const auto& board : scene.artboards) boxes[board.id] = board.world_bounds;
  std::vector<SemanticObjectBounds> result;
  result.reserve(boxes.size());
  for (const auto& [id, rect] : boxes) result.push_back({id, rect.x, rect.y, rect.width, rect.height});
  return result;
}

SemanticSelectionPreview::SemanticSelectionPreview(ProductCanvas& canvas, HierarchyTree* tree)
    : QWidget(tree ? tree->viewport() : &canvas), canvas_(canvas), tree_(tree) {
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_NoSystemBackground);
  setFocusPolicy(Qt::NoFocus);
  setObjectName(tree ? "SemanticSelectionTreePreview" : "SemanticSelectionCanvasPreview");
}
void SemanticSelectionPreview::set_result(const std::vector<SemanticObjectBounds>& bounds, const std::vector<Uuid>& ids) {
  ids_ = {ids.begin(), ids.end()};
  bounds_.clear();
  if (!tree_) for (const auto& box : bounds) if (ids_.contains(box.owner)) bounds_.push_back(box);
  update();
}
void SemanticSelectionPreview::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  QColor accent = palette().color(QPalette::Highlight);
  QColor wash = accent; wash.setAlpha(28);
  painter.setPen(QPen(accent, 1.5, Qt::DashLine)); painter.setBrush(wash);
  if (tree_) {
    const qreal radius = vecto::ui::windows::ui_corner_radius(2, this);
    auto index = tree_->indexAt(QPoint(8, 1));
    if (!index.isValid()) index = tree_->model()->index(0, 0);
    for (; index.isValid(); index = tree_->indexBelow(index)) {
      const auto rect = tree_->visualRect(index);
      if (rect.top() >= height()) break;
      const auto* key = tree_->hierarchyModel().rowKey(index);
      if (key && hierarchy_owner_kind(key->kind) && ids_.contains(key->id))
        painter.drawRoundedRect(QRectF(1, rect.top() + 1, width() - 3, rect.height() - 2), radius, radius);
    }
    return;
  }
  painter.setRenderHint(QPainter::Antialiasing);
  for (const auto& b : bounds_) {
    QPolygonF polygon;
    polygon << canvas_.view_point_for_world({b.x, b.y}) << canvas_.view_point_for_world({b.x + b.width, b.y})
            << canvas_.view_point_for_world({b.x + b.width, b.y + b.height}) << canvas_.view_point_for_world({b.x, b.y + b.height});
    if (polygon.boundingRect().intersects(rect())) painter.drawPolygon(polygon);
  }
}
} // namespace vecto_desktop
