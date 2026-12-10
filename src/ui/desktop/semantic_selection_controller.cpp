#include "semantic_selection_controller.hpp"
#include "semantic_selection_bar.hpp"
#include "semantic_selection_preview.hpp"
#include "desktop_shell.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/hierarchy_tree.hpp"
#include "../windows/hierarchy_model.hpp"
#include "../windows/swatches_panel.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QScrollBar>
#include <algorithm>

namespace vecto_desktop {
using namespace vecto::core;
using namespace vecto::ui::windows;
namespace {
bool needs_reference(const SemanticSelectionQuery& query) {
  return query.references.empty() && std::ranges::any_of(query.conditions, [](const auto& condition) {
    return condition.kind == SemanticConditionKind::similar;
  });
}
}
SemanticSelectionController::SemanticSelectionController(DesktopShell& shell, HierarchyTree& tree, SwatchesPanel& swatches,
                                                         QObject* parent)
    : QObject(parent), shell_(shell), tree_(tree), swatches_(swatches) {
  refresh_timer_.setSingleShot(true); refresh_timer_.setInterval(25);
  connect(&refresh_timer_, &QTimer::timeout, this, &SemanticSelectionController::refresh);
  snapshot_timer_.setInterval(80);
  connect(&snapshot_timer_, &QTimer::timeout, this, &SemanticSelectionController::check_snapshot);
  const auto repaint_tree = [this] { if (tree_preview_) tree_preview_->update(); };
  connect(tree_.verticalScrollBar(), &QScrollBar::valueChanged, this, repaint_tree);
  connect(&tree_, &HierarchyTree::expanded, this, repaint_tree);
  connect(&tree_, &HierarchyTree::collapsed, this, repaint_tree);
  qApp->installEventFilter(this);
}
SemanticSelectionController::~SemanticSelectionController() {
  qApp->removeEventFilter(this);
  delete bar_; delete canvas_preview_; delete tree_preview_;
}
void SemanticSelectionController::start(SemanticCondition condition) {
  finish(false);
  auto& editor = shell_.editor();
  (void)editor.timeline.set_playing(false);
  const auto& document = editor.session.evaluated_document();
  std::vector<SemanticAppearanceSource> sources;
  auto bounds = semantic_selection_bounds(editor, document, sources);
  index_ = std::make_unique<SemanticSelectionIndex>(document, std::move(bounds), std::move(sources));
  document_session_ = editor.session.document_session_generation();
  revision_ = editor.session.document().mutation_revision();
  selection_generation_ = editor.session.selection_intent_generation();
  frame_ = editor.timeline.current_frame();
  SemanticSelectionQuery query;
  query.original = editor.session.selection().ordered;
  if (const auto primary = editor.session.selection().primary) query.references.push_back(*primary);
  query.context = shell_.canvas().canvas_group_scope();
  if (!query.context) query.context = editor.session.active_artboard_id();
  if (shell_.canvas().color_key_targets) {
    const auto targets = shell_.canvas().color_key_targets();
    if (!targets.empty()) query.active_entry = targets.front().entry;
  }
  if (condition.kind == SemanticConditionKind::using_swatch) {
    if (const auto& selected = swatches_.selectedSwatches(); !selected.empty()) condition.resource = selected.front();
  } else if (condition.kind == SemanticConditionKind::using_style) {
    if (const auto* key = tree_.hierarchyModel().rowKey(tree_.currentIndex()); key && !key->definition.empty())
      condition.resource = key->definition;
    else if (!query.references.empty())
      if (const auto* appearance = document.appearance.appearance_of(query.references.front()); appearance && !appearance->style_tags.empty())
        if (const auto* tag = document.appearance.find_style_tag(appearance->style_tags.front())) condition.resource = tag->definition;
  } else if (condition.kind == SemanticConditionKind::using_instance && !query.references.empty()) {
    const auto& reference = query.references.front();
    condition.resource = document.find_instance(reference) ? document.find_instance(reference)->source : reference;
  } else if (condition.kind == SemanticConditionKind::using_pattern && !query.references.empty()) {
    if (const auto* appearance = document.appearance.appearance_of(query.references.front()))
      for (const auto& entry : appearance->base_entries)
        if (entry.material.type == FillMaterialType::pattern && entry.material.pattern_source) {
          condition.resource = *entry.material.pattern_source; break;
        }
  }
  query.conditions.push_back(std::move(condition));
  bar_ = new SemanticSelectionBar(index_->document(), std::move(query), &shell_.canvas());
  bar_->changed = [this] { refresh_timer_.start(); };
  bar_->accept = [this] { finish(true); };
  bar_->cancel = [this] { finish(false); };
  bar_->pick_reference = [this] {
    picking_ = true; shell_.show_status("Pick a reference on the canvas or in Objects. Escape cancels the preview.");
    shell_.canvas().setFocus(Qt::OtherFocusReason);
  };
  canvas_preview_ = new SemanticSelectionPreview(shell_.canvas());
  tree_preview_ = new SemanticSelectionPreview(shell_.canvas(), &tree_);
  layout(); canvas_preview_->show(); tree_preview_->show(); bar_->show(); bar_->raise();
  picking_ = needs_reference(bar_->query());
  snapshot_timer_.start(); refresh();
  shell_.show_status("Selection preview — adjust conditions, then Accept or Cancel. Pan and zoom remain available.");
}
bool SemanticSelectionController::snapshot_valid() const {
  const auto& editor = shell_.editor();
  return document_session_ == editor.session.document_session_generation() &&
         revision_ == editor.session.document().mutation_revision() &&
         selection_generation_ == editor.session.selection_intent_generation() &&
         frame_ == editor.timeline.current_frame() && !editor.timeline.playing();
}
void SemanticSelectionController::check_snapshot() {
  if (!bar_) return;
  if (!snapshot_valid()) {
    finish(false); shell_.show_status("Selection preview canceled because the document, selection, or frame changed."); return;
  }
  const auto origin = shell_.canvas().view_point_for_world({0, 0});
  const auto unit = shell_.canvas().view_point_for_world({1, 1});
  if (origin != origin_ || unit != unit_) {
    origin_ = origin; unit_ = unit; canvas_preview_->update();
  }
}
void SemanticSelectionController::layout() {
  if (!bar_) return;
  auto& canvas = shell_.canvas();
  const auto* mode = canvas.canvas_mode_control();
  const int top = mode && mode->isVisible() ? std::max(48, mode->geometry().bottom() + 8) : 12;
  const int rows = static_cast<int>(bar_->query().conditions.size());
  bar_->setGeometry(12, top, std::max(260, std::min(890, canvas.width() - 24)),
                    std::min(300, 132 + std::min(rows, 4) * 38));
  if (canvas_preview_) canvas_preview_->setGeometry(canvas.rect());
  if (tree_preview_) tree_preview_->setGeometry(tree_.viewport()->rect());
  bar_->raise();
}
void SemanticSelectionController::refresh() {
  if (!bar_ || !snapshot_valid()) { if (bar_) finish(false); return; }
  const auto& query = bar_->query();
  const bool missing = needs_reference(query);
  result_ = missing ? query.original : index_->select(query);
  QString name;
  if (!query.references.empty()) name = QString::fromStdString(std::string(index_->document().name_of(query.references.front())));
  bar_->set_result(result_.size(), missing, name);
  canvas_preview_->set_result(index_->bounds(), result_);
  tree_preview_->set_result(index_->bounds(), result_);
  layout();
}
void SemanticSelectionController::finish(bool accept) {
  if (!bar_) return;
  if (accept && (!snapshot_valid() || needs_reference(bar_->query()))) return;
  if (accept) refresh(); // A click/Enter includes the latest, possibly debounced, field edit.
  refresh_timer_.stop(); snapshot_timer_.stop();
  const auto primary = shell_.editor().session.selection().primary;
  bar_->changed = {}; bar_->accept = {}; bar_->cancel = {}; bar_->pick_reference = {};
  bar_->hide(); bar_->deleteLater(); bar_ = nullptr;
  canvas_preview_->hide(); canvas_preview_->deleteLater(); canvas_preview_ = nullptr;
  tree_preview_->hide(); tree_preview_->deleteLater(); tree_preview_ = nullptr;
  picking_ = navigating_ = false;
  if (accept) {
    const auto keep_primary = primary && std::ranges::find(result_, *primary) != result_.end() ? primary : std::nullopt;
    const auto result = shell_.editor().session.set_selection(result_, keep_primary);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else shell_.show_status(QString("Selected %1 objects").arg(result_.size()));
    shell_.canvas().submit_scene(); shell_.sync_panels({});
  } else shell_.show_status("Selection preview canceled");
}
bool SemanticSelectionController::eventFilter(QObject* watched, QEvent* event) {
  if (!bar_) return false;
  auto* widget = qobject_cast<QWidget*>(watched);
  const bool canvas = watched == &shell_.canvas();
  const bool tree = watched == tree_.viewport() || watched == &tree_;
  const bool controls = widget && (widget == bar_ || bar_->isAncestorOf(widget));
  if ((canvas || watched == tree_.viewport()) && event->type() == QEvent::Resize) layout();
  if ((canvas || tree || controls) && !QApplication::activePopupWidget() &&
      (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
      event->accept();
      if (event->type() == QEvent::KeyPress) finish(key->key() != Qt::Key_Escape);
      return true;
    }
    if ((canvas || tree) && key->key() != Qt::Key_Space && key->key() != Qt::Key_Alt &&
        key->key() != Qt::Key_Control && key->key() != Qt::Key_Shift) { event->accept(); return true; }
  }
  if (!canvas && !tree) return false;
  if (event->type() == QEvent::ContextMenu || event->type() == QEvent::DragEnter || event->type() == QEvent::Drop)
    return true;
  if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick || event->type() == QEvent::TabletPress) {
    const auto* mouse = static_cast<QSinglePointEvent*>(event);
    if (canvas && shell_.canvas().semantic_navigation_press(mouse->button(), mouse->modifiers())) { navigating_ = true; return false; }
    if (picking_ && mouse->button() == Qt::LeftButton) {
      std::optional<Uuid> reference;
      if (canvas) reference = shell_.canvas().semantic_reference_at(mouse->position());
      else if (const auto* key = tree_.hierarchyModel().rowKey(tree_.indexAt(mouse->position().toPoint())))
        reference = hierarchy_owner_kind(key->kind) ? key->id : key->owner;
      if (reference && index_->document().contains_node(*reference)) { picking_ = false; bar_->set_reference(*reference); }
    }
    event->accept(); return true;
  }
  if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::TabletRelease) {
    if (navigating_) { navigating_ = false; return false; }
    event->accept(); return true;
  }
  if ((event->type() == QEvent::MouseMove || event->type() == QEvent::TabletMove) && !navigating_) { event->accept(); return true; }
  return false;
}
} // namespace vecto_desktop
