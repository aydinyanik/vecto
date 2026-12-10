#include "desktop_harness_window.hpp"
#include "application_settings.hpp"

#include "vecto/core/document_codec.hpp"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtGui/QCursor>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_object_manager_navigation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Object Manager navigation: %s\n", message); }
    return ok;
  };
  auto* tree = object_manager_->tree();
  auto* menu_button = findChild<QPushButton*>(QStringLiteral("ObjectManagerSettings"));
  auto* menu = findChild<QMenu*>(QStringLiteral("ObjectManagerSettingsMenu"));
  auto* follow = findChild<QAction*>(QStringLiteral("ObjectManagerFollowSelection"));
  auto* fold = findChild<QAction*>(QStringLiteral("ObjectManagerFoldSelected"));
  auto* unfold = findChild<QAction*>(QStringLiteral("ObjectManagerUnfoldSelected"));
  auto* fold_all = findChild<QAction*>(QStringLiteral("ObjectManagerFoldAll"));
  auto* unfold_all = findChild<QAction*>(QStringLiteral("ObjectManagerUnfoldAll"));
  if (!check(menu_button && menu && follow && fold && unfold && fold_all && unfold_all,
             "production settings menu and commands exist")) return false;
  check(!menu_button->icon().isNull() && follow->isChecked(), "themed hamburger and default Follow Selection");

  raise(); activateWindow(); QApplication::processEvents();
  Document source = Document::make_new();
  const auto board = source.artboard().id;
  for (int i = 0; i < 24; ++i) (void)source.create_rectangle(board, {1500, 700});
  const auto branch = source.create_group({board, {}, 24});
  const int children = std::max(2, tree->viewport()->height() * 3 / (4 * 32) - 2);
  (void)source.create_rectangle({board, branch, 0}, {.position = {400, 300}});
  for (int i = 1; i < children; ++i)
    (void)source.create_rectangle({board, branch, static_cast<std::size_t>(i)}, {.position = {1200, 700}});
  const auto nested = source.create_group({board, branch, static_cast<std::size_t>(children)});
  for (int i = 0; i < 40; ++i)
    (void)source.create_rectangle({board, nested, static_cast<std::size_t>(i)}, {.position = {1200, 700}});
  for (int i = 0; i < 24; ++i) (void)source.create_rectangle(board, {1500, 700});
  QTemporaryDir directory;
  if (!check(directory.isValid(), "fixture directory")) return false;
  const auto path = std::filesystem::path(directory.filePath(QStringLiteral("navigation.vecto")).toStdString());
  if (!check(DocumentCodec::write_atomic(path, source).ok && editor_.session.open(path).ok,
             "load navigation fixture")) return false;
  canvas_->activate_move_tool(); canvas_->submit_scene(); sync_panels();
  canvas_->fit_canvas(); QApplication::processEvents();
  auto& model = tree->hierarchyModel();
  const auto root = model.rowIndex(board), group = model.rowIndex(branch), inner = model.rowIndex(nested);
  const auto select = [&](const Uuid& id) {
    check(editor_.session.set_selection(id).ok, "set fixture selection");
    sync_panels();
  };
  const auto click = [](QWidget* widget, QPointF point) {
    QCursor::setPos(widget->mapToGlobal(point.toPoint()));
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, point, widget->mapToGlobal(point.toPoint()), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(widget, &event);
    }
    QApplication::processEvents();
  };
  const auto frame_key = [&](QWidget* hovered) {
    const auto local = hovered->rect().center();
    const auto global = hovered->mapToGlobal(local);
    QCursor::setPos(global);
    hovered->setFocus(); QGuiApplication::sync();
    // Route an actual motion event through the shared mouse/pen pointer tracker;
    // warping the native cursor alone does not update its last-event position.
    QMouseEvent move(QEvent::MouseMove, local, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(hovered, &move);
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event(type, Qt::Key_F, Qt::NoModifier, QStringLiteral("f"));
      QApplication::sendEvent(hovered, &event);
    }
    QApplication::processEvents();
  };
  select(branch);
  tree->setExpanded(group, false);
  const auto artwork = editor_.session.document();
  const auto selection = editor_.session.selection();
  const auto undo = editor_.session.undo_size();
  const auto canvas_before = canvas_->view_point_for_world({400, 300});
  const auto zoom_before = canvas_->zoom_scale();
  // Prints the measured rows beside a failed framing check.
  const auto rows_detail = [&](const char* label) {
    std::fprintf(stderr, "Object Manager navigation: %s: group_top=%d group_center=%d viewport_height=%d "
        "scroll=%d/%d group_expanded=%d inner_expanded=%d current_row_is_group=%d\n",
        label, tree->visualRect(group).top(), tree->visualRect(group).center().y(),
        tree->viewport()->height(), tree->verticalScrollBar()->value(),
        tree->verticalScrollBar()->maximum(), tree->isExpanded(group), tree->isExpanded(inner),
        tree->currentIndex() == group);
  };
  frame_key(tree);
  if (!check(std::abs(tree->visualRect(group).center().y() - tree->viewport()->height() / 2) <= 1,
             "F over manager centers folded selected row"))
    rows_detail("after F over the folded row");
  if (!check(!tree->isExpanded(group) && canvas_->zoom_scale() == zoom_before &&
                 canvas_->view_point_for_world({400, 300}) == canvas_before,
             "tree framing preserves explicit fold and canvas camera")) {
    const auto canvas_after = canvas_->view_point_for_world({400, 300});
    std::fprintf(stderr, "Object Manager navigation: group_expanded=%d zoom=%.6f->%.6f "
        "canvas_point=%.3f,%.3f->%.3f,%.3f\n",
        tree->isExpanded(group), zoom_before, canvas_->zoom_scale(),
        canvas_before.x(), canvas_before.y(), canvas_after.x(), canvas_after.y());
  }
  tree->setExpanded(group, true); tree->setExpanded(inner, false);
  frame_key(tree);
  int last_bottom = 0;
  for (int i = 0; i < model.rowCount(group); ++i)
    last_bottom = std::max(last_bottom, tree->visualRect(model.index(i, 0, group)).bottom());
  if (!check(tree->visualRect(group).top() > 0 &&
                 tree->visualRect(group).center().y() < tree->viewport()->height() / 2 &&
                 last_bottom == tree->viewport()->height() - 1,
             "framing moves a medium branch up just enough to fit its children")) {
    std::fprintf(stderr, "Object Manager navigation: medium branch children=%d last_child_bottom=%d\n",
        model.rowCount(group), last_bottom);
    rows_detail("after F over the medium branch");
  }
  tree->setExpanded(inner, true);
  frame_key(tree);
  if (!check(tree->visualRect(group).top() == 0, "oversized hierarchy frames its selected parent at the top"))
    rows_detail("after F over the oversized branch");
  fold->trigger();
  check(!tree->isExpanded(group) && !tree->isExpanded(inner) && tree->isExpanded(root),
        "Fold Selected recursively folds hidden descendants without folding ancestors");
  unfold->trigger();
  check(tree->isExpanded(group) && tree->isExpanded(inner), "Unfold Selected restores the entire selected branch");
  fold_all->trigger();
  check(!tree->isExpanded(root) && !tree->isExpanded(group) && !tree->isExpanded(inner), "Fold All includes artboards");
  unfold_all->trigger();
  check(tree->isExpanded(root) && tree->isExpanded(group) && tree->isExpanded(inner), "Unfold All includes hidden branches");
  check(editor_.session.document() == artwork && editor_.session.selection() == selection &&
            editor_.session.undo_size() == undo, "frame/fold commands preserve artwork, selection and undo");

  follow->setChecked(false);
  check(!vecto::ui::windows::application_settings().value("interface/objectManagerFollowSelection", true).toBool(),
        "Follow Selection preference persists");
  check(editor_.session.clear_selection().ok, "clear selection before viewport click"); sync_panels();
  tree->setExpanded(group, false); tree->verticalScrollBar()->setValue(0);
  click(canvas_, canvas_->view_point_for_world({400, 300}));
  if (!check(editor_.session.selection().primary == branch, "viewport click selects the fixture group owner")) {
    const auto& primary = editor_.session.selection().primary;
    std::fprintf(stderr, "Object Manager navigation: clicked selection=%s (expected group %s)\n",
        primary ? primary->text().c_str() : "none", branch.text().c_str());
  }
  if (!check(!tree->isExpanded(group) && tree->verticalScrollBar()->value() == 0,
             "Follow Selection off preserves manager folds and scroll"))
    rows_detail("after a viewport click with Follow Selection off");
  follow->setChecked(true);
  check(editor_.session.clear_selection().ok, "clear selection before following viewport"); sync_panels();
  tree->setExpanded(root, false);
  click(canvas_, canvas_->view_point_for_world({400, 300}));
  check(editor_.session.selection().primary == branch, "viewport click reselects the fixture group owner");
  if (!check(tree->isExpanded(root) && !tree->isExpanded(group) &&
                 std::abs(tree->visualRect(group).center().y() - tree->viewport()->height() / 2) <= 1,
             "viewport selection follows and reveals the selected hierarchy")) {
    std::fprintf(stderr, "Object Manager navigation: artboard_expanded=%d\n", tree->isExpanded(root));
    rows_detail("after a viewport click with Follow Selection on");
  }

  const auto other = tree->indexAbove(group);
  tree->scrollTo(other, QAbstractItemView::PositionAtCenter);
  tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->value() + 32);
  const auto scroll_before_click = tree->verticalScrollBar()->value();
  click(tree->viewport(), {tree->viewport()->width() / 2.0, static_cast<double>(tree->visualRect(other).center().y())});
  if (!check(tree->currentIndex() == other && tree->verticalScrollBar()->value() == scroll_before_click,
             "Object Manager row clicks never auto-frame with Follow Selection enabled"))
    std::fprintf(stderr, "Object Manager navigation: clicked_row_current=%d scroll=%d->%d\n",
        tree->currentIndex() == other, scroll_before_click, tree->verticalScrollBar()->value());
  canvas_->set_zoom_scale(0.25);
  frame_key(canvas_);
  if (!check(canvas_->zoom_scale() != 0.25, "F over the viewport still frames artwork"))
    std::fprintf(stderr, "Object Manager navigation: viewport F left zoom at %.6f\n", canvas_->zoom_scale());
  if (!check(tree->verticalScrollBar()->value() == scroll_before_click,
             "viewport F leaves Object Manager framing alone"))
    std::fprintf(stderr, "Object Manager navigation: scroll=%d->%d after viewport F\n",
        scroll_before_click, tree->verticalScrollBar()->value());
  menu_button->click(); QApplication::processEvents();
  check(menu->isVisible(), "hamburger opens the production menu");
  menu->close();
  return passed;
}

}  // namespace vecto_desktop
