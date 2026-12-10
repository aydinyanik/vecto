#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "hotkey_preferences.hpp"
#include "searchable_menu.hpp"
#include "../numeric_field.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

#include <QtCore/QEventLoop>
#include <QtGui/QPointingDevice>
#include <QtGui/QStyleHints>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <QtGui/qpa/qwindowsysteminterface_p.h>
#include <QtWidgets/QWidgetAction>

#include <optional>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_primitive_creation_smoke() {
  const auto mouse = [](QWidget* widget, QEvent::Type type, QPointF point,
                        Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(type, point, widget->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
    QApplication::sendEvent(widget, &event);
  };
  const auto click = [&](QWidget* widget, QPointF point,
                         Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    mouse(widget, QEvent::MouseButtonPress, point, modifiers);
    mouse(widget, QEvent::MouseButtonRelease, point, modifiers);
  };
  const auto before = editor_.session.document();
  const auto selection = editor_.session.selection();
  const auto history = editor_.session.undo_size();
  const auto saved_snap = workspace_.snap_preferences;
  const auto snap_items = snap_control_->menu()->actions();
  if (snap_items.size() < 3 || snap_items[0]->text() != QStringLiteral("All") ||
      snap_items[1]->text() != QStringLiteral("None") || !snap_items[2]->isSeparator()) {
    std::fprintf(stderr, "Primitive drawing smoke step failed: snap menu starts with All, None, separator (items=%lld)\n",
                 static_cast<long long>(snap_items.size()));
    return false;
  }
  const auto choose_snap = [&](QAction* action) {
    snap_control_->menu()->popup(snap_control_->menu_button()->mapToGlobal(QPoint(0, snap_control_->menu_button()->height())));
    QApplication::processEvents();
    click(snap_control_->menu(), snap_control_->menu()->actionGeometry(action).center());
  };
  bool passed = true;
  // Names each failed step; callers print measured values next to it.
  const auto expect = [&passed](bool ok, const char* step) {
    if (ok) return true;
    passed = false;
    std::fprintf(stderr, "Primitive drawing smoke step failed: %s\n", step);
    return false;
  };
#include "desktop_creation_menu_smoke.inc"
  {
    // Deliver keys through Qt's popup routing after nested menus take focus.
    QMenu search_menu(this);
    auto* branch = search_menu.addMenu(QStringLiteral("Points"));
    auto* nested = branch->addMenu(QStringLiteral("Connections"));
    auto* result = nested->addAction(QStringLiteral("Connect Nearest Points"));
    auto* search = qobject_cast<QLineEdit*>(add_menu_search(
        search_menu, QStringLiteral("submenuFocusSearch"), {}, {}));
    search_menu.popup(canvas_->mapToGlobal(QPoint(12, 12)));
    QApplication::processEvents();
    search_menu.setActiveAction(branch->menuAction());
    branch->popup(search_menu.mapToGlobal(
        search_menu.actionGeometry(branch->menuAction()).topRight()));
    branch->setActiveAction(nested->menuAction());
    nested->popup(branch->mapToGlobal(
        branch->actionGeometry(nested->menuAction()).topRight()));
    nested->setFocus(Qt::PopupFocusReason);
    QApplication::processEvents();
    const auto key = [&](int code, const QString& text = {}) {
      auto* popup = QApplication::activePopupWidget();
      if (!popup) {
        passed = false;
        std::fprintf(stderr, "Submenu search focus: no active popup receives key %d\n", code);
        return;
      }
      QWindowSystemInterface::handleKeyEvent(
          popup->windowHandle(), QEvent::KeyPress, code, Qt::NoModifier, text);
      QWindowSystemInterface::flushWindowSystemEvents();
      popup = QApplication::activePopupWidget();
      if (popup) {
        QWindowSystemInterface::handleKeyEvent(
            popup->windowHandle(), QEvent::KeyRelease, code, Qt::NoModifier, text);
        QWindowSystemInterface::flushWindowSystemEvents();
      }
      QApplication::processEvents();
    };
    const auto check_search = [&](bool ok, const char* label) {
      if (!ok) {
        passed = false;
        std::fprintf(stderr, "Submenu search focus: %s\n", label);
      }
    };
    check_search(QApplication::activePopupWidget() == nested,
                 "nested menu owns keyboard input before typing");
    key(Qt::Key_Down);
    check_search(nested->isVisible() && nested->activeAction() == result && search->text().isEmpty(),
                 "arrow keys still navigate the submenu");
    key(Qt::Key_C, QStringLiteral("c"));
    check_search(search->text() == QStringLiteral("c") && search->hasFocus() &&
                     search_menu.isVisible() && !branch->isVisible() && !nested->isVisible() &&
                     search_menu.actions().value(1) == result,
                 "typing in a submenu resumes search and closes nested popups");
    key(Qt::Key_O, QStringLiteral("o"));
    key(Qt::Key_Backspace);
    check_search(search->text() == QStringLiteral("c"),
                 "continued typing and backspace stay in the search field");
    key(Qt::Key_Escape);
    check_search(!search_menu.isVisible(), "Escape closes the search menu");
    search_menu.close();
  }
  for (int option = 0; option < 2; ++option) {
    choose_snap(snap_items[option]);
    const bool enabled = option == 0;
    if (!expect(workspace_.snap_preferences.enabled == enabled &&
                    canvas_->snap_preferences().enabled == enabled &&
                    snap_control_->button()->isChecked() == enabled,
                "snap menu All/None sets the snap switch"))
      std::fprintf(stderr, "  option=%d workspace=%d canvas=%d button=%d\n", option,
                   workspace_.snap_preferences.enabled, canvas_->snap_preferences().enabled,
                   snap_control_->button()->isChecked());
    for (const auto& [key, action] : snap_control_->actions()) {
      // View toggles share the menu map but are not snap targets.
      if (key == "show-grid" || key == "show-layout-guides") continue;
      if (!expect(action->isChecked() == enabled, "snap menu All/None sets every snap target"))
        std::fprintf(stderr, "  option=%d target=%s checked=%d\n", option,
                     key.c_str(), action->isChecked());
    }
    if (!expect(workspace_.snap_preferences.text_baselines == enabled &&
                    workspace_.snap_preferences.show_grid == saved_snap.show_grid &&
                    workspace_.snap_preferences.grid_size == saved_snap.grid_size &&
                    workspace_.snap_preferences.angle_increment_degrees ==
                        saved_snap.angle_increment_degrees,
                "snap menu All/None keeps grid view settings"))
      std::fprintf(stderr, "  option=%d baselines=%d show_grid=%d/%d grid=%g/%g angle=%g/%g\n",
                   option, workspace_.snap_preferences.text_baselines,
                   workspace_.snap_preferences.show_grid, saved_snap.show_grid,
                   static_cast<double>(workspace_.snap_preferences.grid_size),
                   static_cast<double>(saved_snap.grid_size),
                   static_cast<double>(workspace_.snap_preferences.angle_increment_degrees),
                   static_cast<double>(saved_snap.angle_increment_degrees));
  }
  tool_rail_->shape_tool()->setDefaultAction(creation_actions_->create_rectangle_action());
  const QPointF rail_point{10.0, tool_rail_->shape_tool()->height() * 0.5};
  editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::transform_box);
  click(tool_rail_->shape_tool(), rail_point);
  if (!expect(canvas_->primitive_tool_active() && editor_.session.document() == before,
              "rail click arms the primitive tool without editing"))
    std::fprintf(stderr, "  tool_active=%d document_unchanged=%d\n",
                 canvas_->primitive_tool_active(), editor_.session.document() == before);
  const QPointF start{canvas_->width() * 0.3, canvas_->height() * 0.3};
  const QPointF middle = start + QPointF(60, 35), end = start + QPointF(150, 95);
  mouse(canvas_, QEvent::MouseButtonPress, start);
  mouse(canvas_, QEvent::MouseMove, middle);
  QApplication::processEvents();
  const auto created = editor_.session.selection().primary;
  const auto* preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  const double first_width = preview ? preview->width : 0.0;
  if (!expect(preview && first_width > 0 && editor_.session.transaction_active() &&
                  editor_.session.undo_size() == history && !editor_.frame.scene().items.empty(),
              "drag shows a live preview inside one transaction"))
    std::fprintf(stderr, "  preview=%d width=%g transaction=%d undo=%zu/%zu scene_items=%zu\n",
                 preview != nullptr, first_width, editor_.session.transaction_active(),
                 editor_.session.undo_size(), history,
                 static_cast<std::size_t>(editor_.frame.scene().items.size()));
  // An interactive present never waits for the GPU: one requested while the previous
  // frame is still in flight is deferred to the canvas's retry timer (PresentRetry),
  // outside the burst's synchronous preview. Let the first preview frame complete,
  // as it would between a user's pointer moves.
  QEventLoop frame_settle;
  QTimer::singleShot(50, &frame_settle, &QEventLoop::quit);
  frame_settle.exec();
  const auto presented_before = canvas_->metrics().frames_presented;
  const auto updates_before = canvas_->pointer_frame_metrics();
  const auto saved_preview = canvas_->value_previewed;
  const auto saved_present_observer = canvas_->motion_path_present_observer;
  std::uint64_t preview_presents = 0;
  canvas_->value_previewed = [&] {
    const auto timeline_rebuilds = timeline_->transport()->structural_rebuild_count();
    canvas_->motion_path_present_observer = [&](std::uint64_t sequence, const auto& overlay) {
      ++preview_presents;
      // A drag frame must reach the renderer before the shell's timeline work,
      // not wait behind it or incur a second synchronous Present afterwards.
      expect(timeline_->transport()->structural_rebuild_count() == timeline_rebuilds,
             "drag frame presents before timeline rebuild work");
      // Handles cannot be used until release, so a shape being drawn does not show them.
      if (!expect(!overlay.show_handles && !overlay.show_primitive_handles,
                  "shape being drawn hides its handles"))
        std::fprintf(stderr, "  show_handles=%d show_primitive_handles=%d\n",
                     overlay.show_handles, overlay.show_primitive_handles);
      if (saved_present_observer) saved_present_observer(sequence, overlay);
    };
    saved_preview();
    canvas_->motion_path_present_observer = saved_present_observer;
  };
  // A burst must use the newest pointer once, rather than stall input by
  // evaluating/presenting every superseded sample.
  for (int sample = 1; sample <= 24; ++sample)
    mouse(canvas_, QEvent::MouseMove, middle + (end - middle) * (sample / 24.0));
  QApplication::processEvents();
  canvas_->value_previewed = saved_preview;
  const auto updates_after = canvas_->pointer_frame_metrics();
  if (!expect(preview_presents == 1 &&
                  updates_after.samples_received == updates_before.samples_received + 24 &&
                  updates_after.updates_applied == updates_before.updates_applied + 1,
              "a pointer burst coalesces into one applied update and one present"))
    // canvas_presents also counts a present deferred past the preview callback.
    std::fprintf(stderr, "  presents=%llu canvas_presents=+%llu samples=+%lld (want 24) "
                 "updates=+%lld (want 1)\n",
                 static_cast<unsigned long long>(preview_presents),
                 static_cast<unsigned long long>(
                     canvas_->metrics().frames_presented - presented_before),
                 static_cast<long long>(updates_after.samples_received) -
                     static_cast<long long>(updates_before.samples_received),
                 static_cast<long long>(updates_after.updates_applied) -
                     static_cast<long long>(updates_before.updates_applied));
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && preview->width > first_width, "burst grows the preview"))
    std::fprintf(stderr, "  width=%g first=%g\n", preview ? preview->width : -1.0, first_width);
  QKeyEvent shift_down(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
  QApplication::sendEvent(canvas_, &shift_down);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  // Prints the current preview's size and position after a failed step.
  const auto print_preview = [&preview] {
    if (!preview) {
      std::fprintf(stderr, "  preview=none\n");
      return;
    }
    std::fprintf(stderr, "  width=%g height=%g position=%g,%g scale=%g,%g\n", preview->width,
                 preview->height, preview->transform.position.x, preview->transform.position.y,
                 preview->transform.scale.x, preview->transform.scale.y);
  };
  if (!expect(preview && std::abs(preview->width - preview->height) < 1e-6 &&
                  preview->transform.scale == vecto::core::Point{1, 1},
              "Shift during the drag constrains to a square"))
    print_preview();
  QKeyEvent shift_up(QEvent::KeyRelease, Qt::Key_Shift, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &shift_up);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && preview->width > preview->height, "Shift release restores the free size"))
    print_preview();
  const double corner_width = preview ? preview->width : 0.0;
  const double corner_height = preview ? preview->height : 0.0;
  const vecto::core::Point anchor = preview ? vecto::core::Point{
      preview->transform.position.x - corner_width * 0.5,
      preview->transform.position.y - corner_height * 0.5} : vecto::core::Point{};
  QKeyEvent alt_down(QEvent::KeyPress, Qt::Key_Alt, Qt::AltModifier);
  QApplication::sendEvent(canvas_, &alt_down);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && std::abs(preview->width - corner_width * 2) < 1e-6 &&
                  std::abs(preview->height - corner_height * 2) < 1e-6 &&
                  std::abs(preview->transform.position.x - anchor.x) < 1e-6 &&
                  std::abs(preview->transform.position.y - anchor.y) < 1e-6,
              "Alt during the drag draws from the center")) {
    print_preview();
    std::fprintf(stderr, "  want width=%g height=%g position=%g,%g\n", corner_width * 2,
                 corner_height * 2, anchor.x, anchor.y);
  }
  QKeyEvent centered_shift(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier | Qt::AltModifier);
  QApplication::sendEvent(canvas_, &centered_shift);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && std::abs(preview->height - corner_width * 2) < 1e-6,
              "Shift+Alt draws a centered square")) {
    print_preview();
    std::fprintf(stderr, "  want height=%g\n", corner_width * 2);
  }
  QKeyEvent alt_up(QEvent::KeyRelease, Qt::Key_Alt, Qt::ShiftModifier);
  QApplication::sendEvent(canvas_, &alt_up);
  QApplication::sendEvent(canvas_, &shift_up);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && std::abs(preview->width - corner_width) < 1e-6 &&
                  std::abs(preview->height - corner_height) < 1e-6,
              "modifier release restores the corner-anchored size")) {
    print_preview();
    std::fprintf(stderr, "  want width=%g height=%g\n", corner_width, corner_height);
  }
  // Release must flush the final pointer and its modifier even before a timer turn.
  mouse(canvas_, QEvent::MouseMove, end + QPointF(20, 10), Qt::ShiftModifier);
  mouse(canvas_, QEvent::MouseButtonRelease, end + QPointF(20, 10), Qt::ShiftModifier);
  preview = created ? editor_.session.document().find_primitive(*created) : nullptr;
  if (!expect(preview && std::abs(preview->width - preview->height) < 1e-6,
              "release flushes the final Shift pointer"))
    print_preview();
  if (!expect(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1,
              "release commits one history entry"))
    std::fprintf(stderr, "  transaction=%d undo=%zu want=%zu\n",
                 editor_.session.transaction_active(), editor_.session.undo_size(), history + 1);
  if (!expect(!canvas_->primitive_tool_active() && tool_rail_->move_tool()->isChecked() &&
                  editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::parameter_widgets,
              "release returns to the Move tool with parameter widgets"))
    std::fprintf(stderr, "  tool_active=%d move_checked=%d widget_mode=%d\n",
                 canvas_->primitive_tool_active(), tool_rail_->move_tool()->isChecked(),
                 static_cast<int>(editor_.tools.widget_mode()));
  expect(editor_.session.undo().ok && editor_.session.document() == before,
         "undo removes the drawn rectangle");
  click(tool_rail_->shape_tool(), rail_point);
  click(canvas_, start);
  if (!expect(editor_.session.document() == before && editor_.session.selection() == selection &&
                  editor_.session.undo_size() == history,
              "a click without drag creates nothing"))
    std::fprintf(stderr, "  document_unchanged=%d selection_unchanged=%d undo=%zu want=%zu\n",
                 editor_.session.document() == before, editor_.session.selection() == selection,
                 editor_.session.undo_size(), history);

  // The opening press can drag-release directly onto a catalog entry.
  mouse(tool_rail_->shape_tool(), QEvent::MouseButtonPress,
        {tool_rail_->shape_tool()->width() - 5.0, tool_rail_->shape_tool()->height() * 0.5});
  QApplication::processEvents();
  auto* star_button = tool_rail_->primitive_catalog()->findChild<QToolButton*>(QStringLiteral("Catalog_CreateStar"));
  if (!expect(tool_rail_->primitive_catalog()->isVisible() && star_button,
              "rail press opens the catalog with a Star entry"))
    std::fprintf(stderr, "  catalog_visible=%d star_button=%d\n",
                 tool_rail_->primitive_catalog()->isVisible(), star_button != nullptr);
  if (star_button) {
    const auto point = QPointF(star_button->mapTo(tool_rail_->primitive_catalog(), star_button->rect().center()));
    mouse(tool_rail_->primitive_catalog(), QEvent::MouseMove, point);
    mouse(tool_rail_->primitive_catalog(), QEvent::MouseButtonRelease, point);
  }
  if (!expect(!tool_rail_->primitive_catalog()->isVisible() && canvas_->primitive_tool_active() &&
                  editor_.session.document() == before,
              "drag-release on the catalog Star arms the tool"))
    std::fprintf(stderr, "  catalog_visible=%d tool_active=%d document_unchanged=%d\n",
                 tool_rail_->primitive_catalog()->isVisible(), canvas_->primitive_tool_active(),
                 editor_.session.document() == before);
  mouse(canvas_, QEvent::MouseButtonPress, start);
  mouse(canvas_, QEvent::MouseMove, end);
  QApplication::processEvents();
  const auto star_selection = editor_.session.selection().primary;
  const auto star_node = star_selection
      ? editor_.session.document().node_kind(*star_selection) : std::nullopt;
  const int star_kind = star_node ? static_cast<int>(*star_node) : -1;
  if (!expect(star_kind == static_cast<int>(vecto::core::NodeKind::star),
              "the armed catalog tool draws a Star"))
    std::fprintf(stderr, "  selected=%d kind=%d\n", star_selection.has_value(), star_kind);
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &escape);
  if (!expect(!editor_.session.transaction_active() && editor_.session.document() == before &&
                  editor_.session.selection() == selection && editor_.session.undo_size() == history,
              "Escape cancels the drawn Star"))
    std::fprintf(stderr, "  transaction=%d document_unchanged=%d selection_unchanged=%d undo=%zu want=%zu\n",
                 editor_.session.transaction_active(), editor_.session.document() == before,
                 editor_.session.selection() == selection, editor_.session.undo_size(), history);

  // Snap both the center anchor and live endpoint; Alt must keep snapping active.
  canvas_->activate_primitive_tool(vecto::core::NodeKind::rectangle);
  canvas_->fit_canvas();
  const auto projection = vecto::core::make_canvas_projection(
      editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
      canvas_->devicePixelRatioF(), {});
  const auto view = [&](vecto::core::Point world) {
    const auto point = projection.world_to_view(world);
    return QPointF(point.x, point.y);
  };
  auto preferences = workspace_.snap_preferences;
  preferences.enabled = preferences.grid = true;
  preferences.grid_size = 40;
  workspace_.snap_preferences = preferences;
  canvas_->set_snap_preferences(preferences);
  const auto center = projection.view_to_world({canvas_->width() * 0.4, canvas_->height() * 0.4});
  const vecto::core::Point snapped_start{std::round(center.x / 40) * 40, std::round(center.y / 40) * 40};
  const vecto::core::Point snapped_end{snapped_start.x + 120, snapped_start.y + 80};
  const QPointF near_start = view(snapped_start) + QPointF(1.5, 1);
  const QPointF near_end = view(snapped_end) + QPointF(2, -1);
  const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  const auto local_start = vecto::core::inverse_transformed_point(snapped_start, board->transform);
  const auto local_end = vecto::core::inverse_transformed_point(snapped_end, board->transform);
  const double snapped_width = std::abs(local_end->x - local_start->x) * 2;
  const double snapped_height = std::abs(local_end->y - local_start->y) * 2;
  mouse(canvas_, QEvent::MouseButtonPress, near_start, Qt::AltModifier);
  mouse(canvas_, QEvent::MouseMove, near_end, Qt::AltModifier);
  QApplication::processEvents();
  auto snapped_id = editor_.session.selection().primary;
  preview = snapped_id ? editor_.session.document().find_primitive(*snapped_id) : nullptr;
  if (!expect(preview && std::abs(preview->width - snapped_width) < 1e-6 &&
                  std::abs(preview->height - snapped_height) < 1e-6 &&
                  std::abs(preview->transform.position.x - local_start->x) < 1e-6 &&
                  std::abs(preview->transform.position.y - local_start->y) < 1e-6 &&
                  preview->transform.scale == vecto::core::Point{1, 1},
              "Alt drag snaps its center and endpoint to the grid")) {
    print_preview();
    std::fprintf(stderr, "  want width=%g height=%g position=%g,%g\n", snapped_width,
                 snapped_height, local_start->x, local_start->y);
  }
  QApplication::sendEvent(canvas_, &centered_shift);
  preview = snapped_id ? editor_.session.document().find_primitive(*snapped_id) : nullptr;
  if (!expect(preview && std::abs(preview->width - snapped_width) < 1e-6 &&
                  std::abs(preview->height - snapped_width) < 1e-6,
              "Shift+Alt snapped drag stays a square")) {
    print_preview();
    std::fprintf(stderr, "  want width=height=%g\n", snapped_width);
  }
  QKeyEvent centered_shift_up(QEvent::KeyRelease, Qt::Key_Shift, Qt::AltModifier);
  QApplication::sendEvent(canvas_, &centered_shift_up);
  mouse(canvas_, QEvent::MouseButtonRelease, near_end, Qt::AltModifier);

  // Reuse the committed rectangle as an object-point target for the next drag.
  preferences.grid = false; preferences.points = true;
  workspace_.snap_preferences = preferences;
  canvas_->set_snap_preferences(preferences);
  const QPointF opposite = view({snapped_start.x - 120, snapped_start.y - 80}) + QPointF(1, 1);
  canvas_->activate_primitive_tool(vecto::core::NodeKind::rectangle);
  mouse(canvas_, QEvent::MouseButtonPress, opposite);
  mouse(canvas_, QEvent::MouseButtonRelease, near_end);
  snapped_id = editor_.session.selection().primary;
  preview = snapped_id ? editor_.session.document().find_primitive(*snapped_id) : nullptr;
  if (!expect(preview && std::abs(preview->width - snapped_width) < 1e-6 &&
                  std::abs(preview->height - snapped_height) < 1e-6,
              "drag snaps to the committed rectangle's points")) {
    print_preview();
    std::fprintf(stderr, "  want width=%g height=%g\n", snapped_width, snapped_height);
  }
  expect(editor_.session.undo().ok && editor_.session.undo().ok &&
             editor_.session.document() == before,
         "two undos remove both snapped rectangles");
  choose_snap(snap_items[1]);
  canvas_->activate_primitive_tool(vecto::core::NodeKind::rectangle);
  mouse(canvas_, QEvent::MouseButtonPress, near_start);
  mouse(canvas_, QEvent::MouseButtonRelease, near_end);
  snapped_id = editor_.session.selection().primary;
  preview = snapped_id ? editor_.session.document().find_primitive(*snapped_id) : nullptr;
  if (!expect(preview && std::abs(preview->width - snapped_width * 0.5) > 1e-6,
              "snapping None leaves the drag unsnapped")) {
    print_preview();
    std::fprintf(stderr, "  snapped width would be %g\n", snapped_width * 0.5);
  }
  expect(editor_.session.undo().ok && editor_.session.document() == before,
         "undo removes the unsnapped rectangle");

  // Actual modified rail clicks must keep the existing hierarchy commands.
  canvas_->activate_move_tool();
  expect(editor_.creation.create_rectangle().ok, "hierarchy fixture rectangle is created");
  const auto source = *editor_.session.selection().primary;
  const auto fixture = editor_.session.document();
  for (auto modifier : {Qt::ControlModifier, Qt::AltModifier, Qt::ShiftModifier}) {
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::transform_box);
    canvas_->activate_node_tool();
    click(tool_rail_->shape_tool(), rail_point, modifier);
    const auto inserted = editor_.session.selection().primary;
    const char* modifier_name = modifier == Qt::ControlModifier ? "Ctrl"
        : modifier == Qt::AltModifier ? "Alt" : "Shift";
    if (!expect(inserted && *inserted != source && !canvas_->primitive_tool_active() &&
                    tool_rail_->move_tool()->isChecked() &&
                    editor_.tools.widget_mode() ==
                        vecto::core::CanvasWidgetMode::parameter_widgets,
                "modified rail click inserts a rectangle and returns to Move"))
      std::fprintf(stderr, "  modifier=%s inserted=%d new=%d tool_active=%d move_checked=%d widget_mode=%d\n",
                   modifier_name, inserted.has_value(), inserted && *inserted != source,
                   canvas_->primitive_tool_active(), tool_rail_->move_tool()->isChecked(),
                   static_cast<int>(editor_.tools.widget_mode()));
    if (inserted) {
      const auto& document = editor_.session.document();
      bool placed = false;
      if (modifier == Qt::ControlModifier)
        placed = document.parent_of(*inserted) == document.parent_of(source);
      else if (modifier == Qt::AltModifier)
        placed = document.parent_of(source) == inserted;
      else placed = document.parent_of(*inserted) == source;
      if (!expect(placed, "modified rail click keeps its hierarchy insertion"))
        std::fprintf(stderr, "  modifier=%s inserted_parent=%d source_parent=%d\n", modifier_name,
                     document.parent_of(*inserted).has_value(),
                     document.parent_of(source).has_value());
    }
    if (!expect(editor_.session.undo().ok && editor_.session.document() == fixture,
                "undo removes the modified-click insertion"))
      std::fprintf(stderr, "  modifier=%s\n", modifier_name);
  }
  expect(editor_.session.undo().ok && editor_.session.document() == before,
         "undo removes the hierarchy fixture");
  workspace_.snap_preferences = saved_snap;
  canvas_->set_snap_preferences(saved_snap);
  persist_layout();
  canvas_->submit_scene(); sync_panels();
  if (!passed) std::fprintf(stderr, "Primitive drawing smoke: input/preview/present-order/coalescing/modifiers/snapping/history/hierarchy failed\n");
  return passed;
}

bool DesktopHarnessWindow::run_tool_shortcut_smoke() {
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Tool shortcuts: %s\n", label); }
  };
  const auto key = [](QObject* target, int code, Qt::KeyboardModifiers mods = Qt::NoModifier,
                      QString text = {}, bool repeat = false) {
    QKeyEvent shortcut(QEvent::ShortcutOverride, code, mods, text, repeat);
    QApplication::sendEvent(target, &shortcut);
    QKeyEvent press(QEvent::KeyPress, code, mods, text, repeat);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, code, mods, text, repeat);
    QApplication::sendEvent(target, &release);
  };
  check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
        editor_.hierarchy.rename_selection("Vector").ok && editor_.creation.create_rectangle().ok, "fixture");
  const auto selected = editor_.session.selection();
  canvas_->activate_move_tool(false);
  sync_panels(); activateWindow(); QApplication::processEvents();
  using Active = bool (ProductCanvas::*)() const noexcept;
  struct Shortcut { int key; Qt::KeyboardModifiers modifiers; Active active; };
  const Shortcut shortcuts[] = {
    {Qt::Key_A, Qt::NoModifier, &ProductCanvas::node_tool_active},
    // Live Corner has no default key: X cycles Color Set colors (hotkey_defaults.cpp).
    {Qt::Key_P, Qt::NoModifier, &ProductCanvas::pen_tool_active},
    {Qt::Key_N, Qt::NoModifier, &ProductCanvas::pencil_tool_active},
    {Qt::Key_K, Qt::ShiftModifier, &ProductCanvas::knife_tool_active},
    {Qt::Key_G, Qt::NoModifier, &ProductCanvas::gradient_tool_active},
    {Qt::Key_T, Qt::NoModifier, &ProductCanvas::text_tool_active},
    {Qt::Key_T, Qt::ShiftModifier, &ProductCanvas::artistic_text_tool_active},
    {Qt::Key_M, Qt::ShiftModifier, &ProductCanvas::shape_builder_tool_active},
  };
  for (const auto& shortcut : shortcuts) {
    object_manager_->tree()->setFocus(Qt::ShortcutFocusReason);
    key(object_manager_->tree(), shortcut.key, shortcut.modifiers, QString(QChar(shortcut.key)));
    check((canvas_->*shortcut.active)(), "Object Manager routes the tool shortcut");
    check(editor_.session.selection() == selected, "tool shortcut preserves Object Manager selection");
  }
  object_manager_->tree()->setFocus();
  key(object_manager_->tree(), Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
  check(tool_rail_->move_tool()->isChecked() && editor_.session.selection() == selected, "V selects Move instead of Vector");
  editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::transform_box);
  object_manager_->tree()->setFocus();
  key(object_manager_->tree()->window()->windowHandle(), Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
  check(editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::parameter_widgets,
        "native V toggles once to Handles");
  key(canvas_, Qt::Key_V, Qt::NoModifier, QStringLiteral("v"), true);
  check(editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::parameter_widgets,
        "held V does not repeatedly toggle modes");
  // Other non-editing panel surfaces must use the same routing.
  for (QWidget* panel : {static_cast<QWidget*>(tool_rail_->shape_tool()), static_cast<QWidget*>(timeline_->transport())}) {
    panel->setFocus();
    // N is Set Playback End while the timeline has focus; Pen has no timeline key.
    key(panel, Qt::Key_P, Qt::NoModifier, QStringLiteral("p"));
    check(canvas_->pen_tool_active(), "panel focus permits tool shortcuts");
    canvas_->activate_move_tool(false);
  }
  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes());
  auto* spin = attributes_panel_->transform_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("transform.position.x"));
  check(spin != nullptr, "production numeric field");
  if (spin) {
    spin->setFocus(); QApplication::processEvents();
    auto* line = spin->findChild<QLineEdit*>();
    check(line && line->isReadOnly(), "idle scrub field");
    key(spin, Qt::Key_P, Qt::NoModifier, QStringLiteral("p"));
    check(canvas_->pen_tool_active(), "idle numeric focus permits tool shortcuts");
  }
  canvas_->activate_move_tool(false);
  header_->search()->setText({}); header_->search()->setFocus();
  key(header_->search(), Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
  key(header_->search(), Qt::Key_M, Qt::ShiftModifier, QStringLiteral("M"));
  check(header_->search()->text() == QStringLiteral("vM") && tool_rail_->move_tool()->isChecked(),
        "search typing retains letters and shifted tool chords");
  key(header_->search(), Qt::Key_Escape); canvas_->setFocus();
  const auto mode = editor_.tools.widget_mode();
  key(canvas_, Qt::Key_V, Qt::AltModifier);
  check(editor_.tools.widget_mode() == mode, "modified letter is not an unmodified tool shortcut");
  check(run_primitive_creation_smoke(), "primitive completion, cancellation and history");
  {
    using namespace vecto::core;
    check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok && editor_.properties.set_properties({
        {std::string(kPrimitiveWidth), 2.0}, {std::string(kPrimitiveHeight), 2.0},
        {std::string(kTransformPositionX), 200.0}, {std::string(kTransformPositionY), 200.0}}).ok,
        "tiny held-V fixture");
    const auto first = *editor_.session.selection().primary;
    check(editor_.creation.create_rectangle(CreationMode::sibling).ok && editor_.properties.set_properties({
        {std::string(kPrimitiveWidth), 2.0}, {std::string(kPrimitiveHeight), 2.0},
        {std::string(kTransformPositionX), 210.0}, {std::string(kTransformPositionY), 215.0}}).ok,
        "second tiny selection");
    const auto second = *editor_.session.selection().primary;
    check(editor_.creation.create_rectangle(CreationMode::sibling).ok && editor_.properties.set_properties({
        {std::string(kTransformPositionX), 600.0}, {std::string(kTransformPositionY), 400.0}}).ok,
        "unselected object under remote pointer");
    const auto other = *editor_.session.selection().primary;
    check(editor_.session.set_selection({first, second}, first).ok, "held-V multi-selection");
    const auto saved_snap = workspace_.snap_preferences;
    workspace_.snap_preferences.enabled = false;
    canvas_->set_snap_preferences(workspace_.snap_preferences);
    canvas_->activate_primitive_tool(NodeKind::rectangle);
    sync_panels(); canvas_->fit_canvas(); canvas_->setFocus(); QApplication::processEvents();
    const auto before = editor_.session.document();
    const auto before_selection = editor_.session.selection();
    const auto before_mode = editor_.tools.widget_mode();
    const auto history = editor_.session.undo_size();
    const auto mouse = [&](QEvent::Type type, QPointF point) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    QKeyEvent hold(QEvent::KeyPress, Qt::Key_V, Qt::NoModifier);
    QKeyEvent let_go(QEvent::KeyRelease, Qt::Key_V, Qt::NoModifier);
    const auto start = canvas_->view_point_for_world({620.0, 420.0});
    const auto end = canvas_->view_point_for_world({660.0, 395.0});
    object_manager_->tree()->setFocus(); QApplication::sendEvent(object_manager_->tree(), &hold);
    key(canvas_, Qt::Key_V, Qt::NoModifier, {}, true);
    const auto click_generation = editor_.frame.scene().generation;
    const auto click_identity = editor_.frame.scene().paint_identity;
    const auto click_quality = editor_.frame.scene().quality;
    mouse(QEvent::MouseButtonPress, start);
    const bool click_pending = !editor_.session.transaction_active();
    mouse(QEvent::MouseButtonRelease, start);
    check(click_pending && !editor_.session.transaction_active() &&
          editor_.frame.scene().generation == click_generation && editor_.frame.scene().paint_identity == click_identity &&
          editor_.frame.scene().quality == click_quality && editor_.session.document() == before &&
          editor_.session.selection() == before_selection && editor_.session.undo_size() == history,
          "selection move click preserves evaluation and history without opening a transaction");
    mouse(QEvent::MouseButtonPress, start);
    mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end);
    QApplication::sendEvent(canvas_, &let_go);
    const auto moved = editor_.session.document();
    const auto close_to = [](Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y) < 1.0e-6; };
    check(close_to(moved.transform_of(first)->position, {240.0, 175.0}) &&
          close_to(moved.transform_of(second)->position, {250.0, 190.0}) &&
          *moved.transform_of(other) == *before.transform_of(other),
          "held V moves tiny selected objects by the remote pointer delta without picking");
    check(editor_.session.selection() == before_selection && editor_.session.undo_size() == history + 1 &&
          !editor_.session.transaction_active() && canvas_->primitive_tool_active() &&
          editor_.tools.widget_mode() == before_mode,
          "held V preserves selection, prior tool and mode, with one move transaction");
    check(editor_.session.undo().ok && editor_.session.document() == before && editor_.session.redo().ok &&
          editor_.session.document() == moved, "held-V move undo and redo");

    check(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(10).ok, "held-V Auto Key setup");
    sync_panels(); canvas_->setFocus(); QApplication::processEvents();
    const auto empty = canvas_->view_point_for_world({800.0, 600.0});
    QApplication::sendEvent(canvas_, &hold);
    mouse(QEvent::MouseButtonPress, empty);
    mouse(QEvent::MouseMove, empty + end - start);
    QApplication::sendEvent(canvas_, &let_go);
    mouse(QEvent::MouseButtonRelease, empty + end - start);
    const auto sampled = sampled_document_at_frame(editor_.session.document(), 10,
        editor_.session.document().mutation_revision() + 1, {});
    check(close_to(sampled->transform_of(first)->position, {280.0, 150.0}) &&
          close_to(sampled->transform_of(second)->position, {290.0, 165.0}),
          "empty-canvas held-V move samples keyed positions");
    check(*editor_.session.document().transform_of(first) == *moved.transform_of(first) &&
          *editor_.session.document().transform_of(second) == *moved.transform_of(second),
          "held-V Auto Key does not bake base intent");
    check(editor_.session.document().find_base_animation_track(first, kTransformPositionX) &&
          editor_.session.selection() == before_selection && canvas_->primitive_tool_active(),
          "held-V move creates tracks and preserves the tool when V releases first");
    const auto* y_track = editor_.session.document().find_base_animation_track(first, kTransformPositionY);
    check(y_track && editor_.timeline.set_animation_track_enabled(y_track->id, false).ok &&
          editor_.timeline.set_auto_key(false).ok, "mixed active/disabled position tracks");
    const auto mixed_before = editor_.session.document();
    sync_panels(); canvas_->setFocus(); QApplication::processEvents();
    QApplication::sendEvent(canvas_, &hold);
    mouse(QEvent::MouseButtonPress, empty);
    mouse(QEvent::MouseButtonRelease, empty + end - start);
    QApplication::sendEvent(canvas_, &let_go);
    const auto mixed_sample = sampled_document_at_frame(editor_.session.document(), 10,
        editor_.session.document().mutation_revision() + 1, {});
    check(close_to(mixed_sample->transform_of(first)->position, {320.0, 150.0}) &&
          close_to(mixed_sample->transform_of(second)->position, {330.0, 140.0}) &&
          close_to(editor_.session.document().transform_of(first)->position, {240.0, 150.0}) &&
          *editor_.session.document().transform_of(second) == *moved.transform_of(second) &&
          *editor_.session.document().find_base_animation_track(first, kTransformPositionY) ==
              *mixed_before.find_base_animation_track(first, kTransformPositionY),
          "held-V moves from sampled positions, edits active keys and preserves disabled keys");
    const auto keyed = editor_.session.document();
    const auto keyed_history = editor_.session.undo_size();
    QApplication::sendEvent(canvas_, &hold);
    mouse(QEvent::MouseButtonPress, empty);
    mouse(QEvent::MouseMove, empty + end - start);
    QApplication::processEvents();
    key(canvas_, Qt::Key_Escape);
    mouse(QEvent::MouseButtonRelease, empty + end - start);
    QApplication::sendEvent(canvas_, &let_go);
    check(editor_.session.document() == keyed && editor_.session.undo_size() == keyed_history &&
          !editor_.session.transaction_active() && canvas_->primitive_tool_active() &&
          editor_.tools.widget_mode() == before_mode, "Escape cancels held-V keys without changing tools");
    QApplication::sendEvent(canvas_, &hold);
    object_manager_->tree()->setFocus(); QApplication::sendEvent(object_manager_->tree(), &let_go);
    check(canvas_->primitive_tool_active() && editor_.tools.widget_mode() == before_mode,
          "focus loss abandons the held shortcut without a tap");
    check(editor_.timeline.set_auto_key(false).ok && editor_.timeline.set_current_frame(0).ok, "restore frame editing");
    workspace_.snap_preferences = saved_snap;
    canvas_->set_snap_preferences(saved_snap);
    canvas_->activate_move_tool(false);
    sync_panels();
  }
  return passed;
}

bool DesktopHarnessWindow::run_timeline_key_tools_smoke() {
  using namespace vecto::core;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Timeline key tools: %s\n", label); }
  };
  if (!editor_.session.new_document().ok || !editor_.creation.create_rectangle().ok) return false;
  const auto owner = *editor_.session.selection().primary;
  for (const auto& [frame, value] : std::array{std::pair{10, 100.0}, std::pair{20, 200.0}, std::pair{40, 100.0}}) {
    if (!editor_.timeline.set_current_frame(frame).ok || !editor_.timeline.set_auto_key(true).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX), value}}).ok) return false;
  }
  if (!editor_.timeline.set_auto_key(false).ok) return false;
  const auto* track = editor_.session.document().find_base_animation_track(owner, kTransformPositionX);
  if (!track || track->keys.size() != 3) return false;
  std::vector<TrackKeyRef> refs;
  for (const auto& key : track->keys) refs.push_back({track->id, key.id});
  workspace_.animation_mode = true;
  workspace_.timeline_expanded = false;
  workspace_.timeline_height = 420;
  apply_layout(); sync_panels(); activateWindow(); QApplication::processEvents();
  auto* panel = timeline_->transport();
  panel->findChild<QComboBox*>(QStringLiteral("timelineMode"))->setCurrentIndex(1);
  QPointingDevice pen(QStringLiteral("timeline regression pen"), 84, QInputDevice::DeviceType::Stylus,
      QPointingDevice::PointerType::Pen,
      QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
      1, 3, QString(), QPointingDeviceUniqueId::fromNumericId(84));
  QWindowSystemInterface::registerInputDevice(&pen);
  bool use_pen = false;
  ulong timestamp = 1000;
  const auto pointer = [&](QWindow* window, QPointF global, QEvent::Type type, Qt::MouseButtons held,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                           std::optional<qreal> pressure = std::nullopt) {
    timestamp += 100;
    const auto local = QHighDpi::toNativeLocalPosition(window->mapFromGlobal(global), window);
    const auto native_global = QHighDpi::toNativeGlobalPosition(global, window);
    if (use_pen) QWindowSystemInterface::handleTabletEvent(window, timestamp, &pen, local, native_global,
        held, pressure.value_or(held == Qt::NoButton ? 0 : 0.5), 0, 0, 0, 0, 0, modifiers);
    // A Wintab driver sends the pen's mouse messages itself, and Qt then synthesizes none.
    if (!use_pen || vecto::ui::TabletInput::driver_sends_pen_mouse())
      QWindowSystemInterface::handleMouseEvent(window, timestamp, local, native_global, held,
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type, modifiers);
    QWindowSystemInterface::flushWindowSystemEvents(); QApplication::processEvents();
  };
  const auto mouse = [&](QWidget& widget, QEvent::Type type, QPointF point, Qt::MouseButtons held,
                         Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    pointer(widget.window()->windowHandle(), widget.mapToGlobal(point), type, held, modifiers);
  };
  const auto click = [&](QWidget& widget) {
    auto* window = widget.window()->windowHandle();
    const auto global = widget.mapToGlobal(QPointF(widget.rect().center()));
    pointer(window, global, QEvent::MouseMove, Qt::NoButton);
    const auto* hit = widget.window()->childAt(widget.window()->mapFromGlobal(global).toPoint());
    if (hit != &widget) std::fprintf(stderr, "Timeline pointer: expected %s, hit %s (visible=%d, enabled=%d)\n",
        qPrintable(widget.objectName()), hit ? qPrintable(hit->objectName()) : "none", widget.isVisible(), widget.isEnabled());
    pointer(window, global, QEvent::MouseButtonPress, Qt::LeftButton);
    pointer(window, global + QPointF(1, 0), QEvent::MouseMove, Qt::LeftButton);
    if (const auto* button = qobject_cast<QAbstractButton*>(&widget); button && !button->isDown())
      std::fprintf(stderr, "Timeline pointer: %s did not receive press (visible=%d, enabled=%d, grab=%s)\n",
          qPrintable(widget.objectName()), widget.isVisible(), widget.isEnabled(),
          QWidget::mouseGrabber() ? qPrintable(QWidget::mouseGrabber()->objectName()) : "none");
    pointer(window, global + QPointF(1, 0), QEvent::MouseButtonRelease, Qt::NoButton);
  };
  auto* overview = dynamic_cast<vecto::ui::windows::TimelineOverview*>(panel->findChild<QWidget*>(QStringLiteral("timelineOverview")));
  if (!overview) {
    std::fprintf(stderr, "Timeline key tools: no overview\n");
    return false;
  }
  for (const bool expanded : {false, true}) {
    use_pen = !expanded;
    workspace_.timeline_expanded = expanded;
    apply_layout(); sync_panels(); QApplication::processEvents();
    QKeyEvent clear(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(overview, &clear);
    mouse(*overview, QEvent::MouseButtonPress, {overview->frameX(5), 40}, Qt::LeftButton);
    mouse(*overview, QEvent::MouseMove, {overview->frameX(45), 40}, Qt::LeftButton);
    mouse(*overview, QEvent::MouseButtonRelease, {overview->frameX(45), 40}, Qt::NoButton);
    QEventLoop settle;
    QTimer::singleShot(150, &settle, &QEventLoop::quit); settle.exec();
    auto* reverse = panel->findChild<QToolButton*>(QStringLiteral("timelineKeySelectionReverse"));
    auto* simplify = panel->findChild<QToolButton*>(QStringLiteral("timelineKeySelectionSimplify"));
    if (!reverse || !reverse->isVisible() || !simplify) {
      std::fprintf(stderr, "Timeline key tools: %s marquee shows no floating tools\n", expanded ? "expanded" : "collapsed");
      return false;
    }
    const auto before = editor_.session.document();
    const auto history = editor_.session.undo_size();
    click(*reverse);
    check(editor_.session.document() != before && editor_.session.undo_size() == history + 1,
          expanded ? "expanded floating Reverse receives native mouse click" : "collapsed floating Reverse receives pen tap");
    if (editor_.session.document() != before) check(editor_.session.undo().ok, "undo floating Reverse");
    sync_panels();
    click(*simplify);
    auto* popup = panel->window()->findChild<QDialog*>(QStringLiteral("curveKeyToolPopup"));
    check(popup && popup->isVisible() && editor_.session.transaction_active(),
          expanded ? "expanded floating Simplify receives native mouse click" : "collapsed floating Simplify receives pen tap");
    if (popup && use_pen) {
      // The proximity recovery under test is the Wayland pen adapter; install it on X11 too.
      std::optional<vecto::ui::TabletInput> pen_adapter;
      if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) pen_adapter.emplace();
      auto* amount = dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(popup->findChild<QWidget*>(QStringLiteral("curveKeyToolAmount")));
      auto* line = amount ? amount->findChild<QLineEdit*>() : nullptr;
      if (!line) return false;
      const double initial = amount->value();
      const QPointF start = line->mapToGlobal(QPoint(15, line->height() / 3));
      const QPointF outside = overview->mapToGlobal(QPoint(overview->width() - 40, overview->height() / 2));
      check(!popup->rect().contains(popup->mapFromGlobal(outside).toPoint()), "scrub endpoint is outside the floating tool");
      // A press soon after the Simplify tap at the same spot would be a double-click.
      timestamp += QGuiApplication::styleHints()->mouseDoubleClickInterval();
      pointer(popup->windowHandle(), start, QEvent::MouseButtonPress, Qt::LeftButton);
      pointer(popup->windowHandle(), start + QPointF(25, 0), QEvent::MouseMove, Qt::LeftButton);
      QWindowSystemInterface::handleTabletEnterLeaveProximityEvent(popup->windowHandle(), timestamp += 100, &pen, false);
      QWindowSystemInterface::handleTabletEnterLeaveProximityEvent(windowHandle(), timestamp += 100, &pen, true);
      QWindowSystemInterface::flushWindowSystemEvents(); QApplication::processEvents();
      pointer(windowHandle(), outside, QEvent::MouseMove, Qt::NoButton, Qt::NoModifier, 0.25);
      pointer(windowHandle(), outside + QPointF(25, 0), QEvent::MouseMove, Qt::NoButton, Qt::NoModifier, 0.3);
      use_pen = false;
      pointer(windowHandle(), mapToGlobal(QPoint(20, 20)), QEvent::MouseMove, Qt::NoButton);
      use_pen = true;
      pointer(windowHandle(), outside + QPointF(40, 0), QEvent::MouseButtonRelease, Qt::NoButton);
      const double expected = std::clamp(vecto::ui::ScrubbableDoubleSpinBox::linearScrubValue(initial,
          vecto::ui::ScrubbableDoubleSpinBox::directionalScrubDistance(outside + QPointF(40, 0) - start),
          Qt::NoModifier, amount->scrubStep()), amount->minimum(), amount->maximum());
      check(std::abs(amount->value() - expected) < 1e-8 && popup->isVisible() &&
            editor_.session.transaction_active() && editor_.session.undo_size() == history && !QWidget::mouseGrabber(),
             "floating Simplify pen scrub survives proximity reset over the playbar without committing");
    }
    if (popup) popup->reject();
    check(editor_.session.document() == before && editor_.session.undo_size() == history,
          "cancel floating tool restores its preview after an outside scrub");
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  use_pen = true;
  check(editor_.timeline.select_timeline_keys({refs[0], refs[1]}).ok, "select graph move keys");
  sync_panels();
  auto* graph = panel->curveEditor()->canvas(); graph->frameAll(); graph->setFocus();
  canvas_->activate_primitive_tool(NodeKind::rectangle);
  graph->setFocus(); QApplication::processEvents();
  const auto key_point = graph->keyPoint(refs[2]);
  if (!key_point) {
    std::fprintf(stderr, "Timeline key tools: graph shows no key point\n");
    return false;
  }
  const auto graph_before = editor_.session.document();
  const auto graph_history = editor_.session.undo_size();
  const auto selection = editor_.timeline.timeline_selection().keys;
  const auto widget_mode = editor_.tools.widget_mode();
  const auto binding = vecto::ui::windows::hotkeys().binding(QStringLiteral("MoveTool"));
  const auto key = [&](QEvent::Type type, int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QWindowSystemInterface::handleKeyEvent(graph->window()->windowHandle(), type, code, modifiers);
    QWindowSystemInterface::flushWindowSystemEvents();
  };
  const auto send_key = [&](QEvent::Type type) { key(type, binding.key, binding.modifiers); };
  mouse(*graph, QEvent::MouseMove, *key_point, Qt::NoButton);
  send_key(QEvent::KeyPress);
  const auto move_cursor = vecto::ui::system_cursor(Qt::SizeAllCursor);
  check(graph->hasFocus() && graph->cursor().shape() == move_cursor.shape() &&
        graph->cursor().hotSpot() == move_cursor.hotSpot() &&
        graph->cursor().pixmap().toImage() == move_cursor.pixmap().toImage(),
        "native Move press is owned by the focused graph");
  mouse(*graph, QEvent::MouseButtonPress, *key_point, Qt::LeftButton, Qt::ShiftModifier);
  mouse(*graph, QEvent::MouseMove, *key_point + QPointF(70, -2), Qt::LeftButton, Qt::ShiftModifier);
  send_key(QEvent::KeyRelease);
  mouse(*graph, QEvent::MouseButtonRelease, *key_point + QPointF(70, -2), Qt::NoButton, Qt::ShiftModifier);
  check(editor_.timeline.timeline_selection().keys == selection && editor_.session.document() != graph_before &&
        canvas_->primitive_tool_active() && editor_.tools.widget_mode() == widget_mode &&
        editor_.session.undo_size() == graph_history + 1,
        "native held Move reaches the graph without repicking or switching the canvas tool");
  const auto* moved = editor_.session.document().find_base_animation_track(refs[0].track);
  const auto* original = graph_before.find_base_animation_track(refs[0].track);
  check(moved && original && moved->keys[0].frame != original->keys[0].frame &&
        moved->keys[0].value == original->keys[0].value && moved->keys[1].value == original->keys[1].value,
        "Shift constrains held Move to time");
  if (editor_.session.document() != graph_before) check(editor_.session.undo().ok, "undo graph held Move");
  sync_panels(); graph->setFocus();
  send_key(QEvent::KeyPress); send_key(QEvent::KeyRelease);
  const auto origin = graph->plotRect().center();
  mouse(*graph, QEvent::MouseButtonPress, origin, Qt::LeftButton, Qt::ShiftModifier);
  mouse(*graph, QEvent::MouseMove, origin + QPointF(2, -45), Qt::LeftButton, Qt::ShiftModifier);
  moved = editor_.session.document().find_base_animation_track(refs[0].track);
  check(moved && original && moved->keys[0].frame == original->keys[0].frame &&
        moved->keys[1].frame == original->keys[1].frame && moved->keys[0].value != original->keys[0].value &&
        editor_.timeline.timeline_selection().keys == selection,
        "tapping Move keeps graph move sticky and Shift constrains values");
  key(QEvent::KeyPress, Qt::Key_Escape);
  mouse(*graph, QEvent::MouseButtonRelease, origin + QPointF(2, -45), Qt::NoButton, Qt::ShiftModifier);
  check(editor_.session.document() == graph_before && editor_.session.undo_size() == graph_history &&
        !editor_.session.transaction_active(), "Escape rolls back sticky graph Move without history");
  return passed;
}

}  // namespace vecto_desktop
