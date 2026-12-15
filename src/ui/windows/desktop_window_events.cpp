#include <QApplication>
#include <QLineEdit>
#include "desktop_window.hpp"
#include "launch_files.hpp"
#include "hierarchy_audio_fx.hpp"
#include "../desktop/color_mixer_bar.hpp"
#include "hotkey_preferences.hpp"
#include "timeline_power_slider.hpp"
#include "../tablet_input.hpp"

#include <QtCore/QDir>
#include <QtCore/QTimer>
#include <QtCore/QFileInfo>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractSlider>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QToolTip>

namespace vecto_desktop {
namespace {

// Keys a focused Node Graph keeps: Ctrl+D duplicates its selected nodes, not the selected
// objects, the Zoom key zooms the graph, not the canvas, and Frame Selected frames the
// selected nodes, not the selected objects. A focused 3D Preview keeps the Zoom key and
// Frame Selected for its camera.
bool panel_owned_key(const QObject* watched, const QEvent* event) {
  const auto type = event->type();
  if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease) return false;
  const auto* key = static_cast<const QKeyEvent*>(event);
  const bool duplicate = type != QEvent::KeyRelease && key->key() == Qt::Key_D && key->modifiers() == Qt::ControlModifier;
  const bool frame = type != QEvent::KeyRelease && hotkeys().matches(QStringLiteral("FrameSelected"), *key);
  if (!duplicate && !frame && !hotkeys().matches(QStringLiteral("ZoomTool"), *key)) return false;
  const auto* widget = qobject_cast<const QWidget*>(watched);
  // Native delivery reaches the QWindow before its focused child widget.
  if (const auto* window = qobject_cast<const QWindow*>(watched)) {
    const auto* focus = QApplication::focusWidget();
    // A native child (the 3D Preview view) has its own QWindow.
    if (focus && (focus->window()->windowHandle() == window || focus->windowHandle() == window)) widget = focus;
  }
  for (; widget; widget = widget->parentWidget()) {
    if (widget->objectName() == QLatin1String("nodeGraphCanvas")) return true;
    if (widget->objectName() == QLatin1String("MaterialPreviewView")) return !duplicate;
  }
  return false;
}

}  // namespace

bool VectoWindow::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  const bool pointer_press = type == QEvent::MouseButtonPress ||
      type == QEvent::MouseButtonDblClick || type == QEvent::TabletPress;
  const bool tooltip_during_drag = type == QEvent::ToolTip &&
      vecto::ui::TabletInput::buttons() != Qt::NoButton;
  if (pointer_press || tooltip_during_drag) {
    // hideText() is delayed by Qt. Retire the surface immediately so it cannot
    // interrupt pointer delivery while the drag is starting (especially on Wayland).
    if (QToolTip::isVisible()) {
      QToolTip::hideText();
      for (auto* widget : QApplication::topLevelWidgets())
        if (widget->windowType() == Qt::ToolTip) widget->hide();
    }
    if (tooltip_during_drag) {
      event->ignore();
      return true;
    }
  }
  track_held_key(event);
  if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress ||
       event->type() == QEvent::KeyRelease) && hotkey_editor_owns_keyboard()) return false;
  if ((event->type() == QEvent::Enter || event->type() == QEvent::MouseMove) &&
      !vecto::ui::TabletInput::parked_pointer(*static_cast<QSinglePointEvent*>(event)))
    if (auto* widget = qobject_cast<QWidget*>(watched)) focus_hovered_panel(widget);
  // Qt can begin a backing-store repaint just before the worker posts its
  // queued wake. Service an already published result between child paints,
  // rather than making motion feedback wait for the entire shell repaint.
  // This uses the ordinary current-intent/generation-checked submission; it
  // neither waits for evaluation nor pumps/reorders incoming input events.
  if (canvas_ && (event->type() == QEvent::Paint || event->type() == QEvent::UpdateRequest)) {
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && widget->window() == this) canvas_->submit_motion_path_completion(true);
  }
  if (object_manager_->tree() && object_manager_->tree()->stateStrokeActive() && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    object_manager_->tree()->cancelStateStroke(); return true;
  }
  if (panel_owned_key(watched, event)) {
    // Claim the shortcut so the key reaches the panel instead of the canvas or an action.
    if (event->type() == QEvent::ShortcutOverride) {
      event->accept();
      return true;
    }
    return false;
  }
  if (canvas_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress ||
                 event->type() == QEvent::KeyRelease) &&
      !QApplication::activePopupWidget() && !QApplication::activeModalWidget() &&
      !QWidget::keyboardGrabber() &&
      (event->type() == QEvent::KeyRelease || (!typing_context() && !ime_composing_))) {
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget) {
      // Native delivery reaches the QWindow before its focused child widget.
      auto* window = qobject_cast<QWindow*>(watched);
      auto* focus = QApplication::focusWidget();
      if (window && focus && focus->window()->windowHandle() == window) widget = focus;
    }
    const bool own_widget = widget && (widget->window() == this ||
        (workspace_docks_ && workspace_docks_->isAncestorOf(widget)));
    // Play / Pause needs its release (hold to preview), which the button-hotkey
    // dispatcher never sees, so the transport handles it before anything else.
    // Focused Object Manager and artboard rows keep Space for activation (below).
    const bool row_activation = widget && event->type() != QEvent::KeyRelease &&
        (widget == object_manager_->tree() || !widget->property("artboardRowId").toString().isEmpty());
    if (timeline_ && own_widget && !row_activation &&
        timeline_->transport()->playbackKey(static_cast<QKeyEvent*>(event)))
      return true;
    // Over the timeline and F-curve editor the held navigation keys (1, 2, 3) pan and
    // zoom those views; the canvas must not claim them or take their focus.
    if (timeline_ && widget && timeline_->transport()->ownsEditorWidget(widget) &&
        (hotkeys().held_key(QStringLiteral("NavigateKeyPan"), *static_cast<QKeyEvent*>(event)) ||
         hotkeys().held_key(QStringLiteral("NavigateKeyDolly"), *static_cast<QKeyEvent*>(event)) ||
         hotkeys().held_key(QStringLiteral("NavigateKeyOrbit"), *static_cast<QKeyEvent*>(event))))
      return false;
    // Resolve graph Move before either the canvas or the global button-hotkey
    // dispatcher can activate the main tool rail and take the graph's focus.
    if (timeline_ && widget == timeline_->transport()->curveEditor()->canvas() &&
        timeline_->transport()->curveEditor()->canvas()->handle_tool_shortcut(
            static_cast<QKeyEvent*>(event))) return true;
    // A focused timeline keeps its own keys (Add Marker on M) over tool keys.
    const bool timeline_key = timeline_ && widget && timeline_->isAncestorOf(widget) &&
        hotkeys().matches_scope(HotkeyScope::timeline, *static_cast<QKeyEvent*>(event));
    if (!timeline_key && widget && (widget->window() == this ||
        (workspace_docks_ && workspace_docks_->isAncestorOf(widget))) &&
        canvas_->handle_tool_shortcut(static_cast<QKeyEvent*>(event))) return true;
  }
  if (event->type() == QEvent::ShortcutOverride &&
      !(static_cast<QKeyEvent*>(event)->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
      (typing_context() || ime_composing_)) {
    event->accept();
    return true;
  }
#include "desktop_scrollbar_cursor_event.inc"
  if (command_palette_->popup() && event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && (widget->window() == this || workspace_docks_->isAncestorOf(widget)) &&
        hotkeys().matches("CommandSearch", *key) && !ime_composing_ &&
        (!typing_context() || (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))) {
      command_palette_->popup()->showAnchored();
      command_palette_->popup()->refreshResults();
      header_->search()->setFocus(Qt::ShortcutFocusReason);
      header_->search()->selectAll();
      return true;
    }
  }
  // The timeline owns key/component editing, including numeric field Escape.
  // Do not turn graph Delete into an object deletion on the canvas.
  if (event->type() == QEvent::KeyPress) {
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (timeline_ && timeline_->owns_key_events(widget))
      return QWidget::eventFilter(watched, event);
  }
  if (context_->boolean_quick_actions() && context_->boolean_quick_actions()->previewActive() &&
      event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    context_->boolean_quick_actions()->cancelPreview();
    sync_panels();
    return true;
  }
  if (event->type() == QEvent::KeyPress &&
      hotkeys().matches("DeleteObjectsMenuAction", *static_cast<QKeyEvent*>(event))) {
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && (widget->window() == this || workspace_docks_->isAncestorOf(widget)) &&
        !typing_context() && !ime_composing_) {
      if (object_manager_->tree()->deleteFocusedTag()) return true;
      if (object_manager_->tree()->hasFocus() && editor_.point_tags.active_point_selection_tag()) {
        delete_selected_objects(); return true;
      }
      if (canvas_->delete_selected_node()) return true;
      delete_selected_objects();
      return true;
    }
  }
  // An application filter sees every event: read the row only where it is used.
  const auto artboard_row = event->type() == QEvent::FocusIn || event->type() == QEvent::KeyPress
      ? watched->property("artboardRowId").toString() : QString{};
  if (!artboard_row.isEmpty() && event->type() == QEvent::FocusIn) {
    if (const auto row = object_manager_->tree()->rowIndex(artboard_row); row.isValid())
      object_manager_->tree()->scrollTo(row, QAbstractItemView::EnsureVisible);
  }
  if (!artboard_row.isEmpty() && event->type() == QEvent::KeyPress) {
    const int key = static_cast<QKeyEvent*>(event)->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
      qobject_cast<QPushButton*>(watched)->click();
      return true;
    }
  }
  // Return in the rename editor propagates here after the delegate queues its
  // commit; activating the row then would close the editor without the new name.
  if (watched == object_manager_->tree() && event->type() == QEvent::KeyPress &&
      !(qobject_cast<QLineEdit*>(QApplication::focusWidget()) &&
        object_manager_->tree()->isAncestorOf(QApplication::focusWidget()))) {
    const auto key = static_cast<QKeyEvent*>(event)->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
      activate_manager_item(object_manager_->tree()->currentIndex());
      return true;
    }
  }
  // Middle-click selects the object with everything below it; item views take mouse
  // presses on their viewport.
  if (watched == object_manager_->tree()->viewport() && event->type() == QEvent::MouseButtonPress &&
      static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton) {
    if (const auto row = object_manager_->tree()->indexAt(static_cast<QMouseEvent*>(event)->position().toPoint()); row.isValid()) {
      const auto kind = row.data(Qt::UserRole + 1).toString();
      if (kind != QStringLiteral("artboard") &&
          kind != QStringLiteral("style-tag") &&
          !kind.startsWith(QStringLiteral("appearance-"))) {
        (void)editor_.session.select(vecto::core::Uuid{row.data(Qt::UserRole).toString().toStdString()},
                             vecto::core::SelectionGesture::branch);
        sync_panels();
        return true;
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

}  // namespace vecto_desktop

#ifdef VECTO_LINKED_IMAGES
namespace vecto_desktop {

void VectoWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls()) {
    for (const auto& url : event->mimeData()->urls())
      if (!url.isLocalFile()) return;
    event->acceptProposedAction();
  }
}

void VectoWindow::dropEvent(QDropEvent* event) {
  QStringList paths, documents;
  for (const auto& url : event->mimeData()->urls()) {
    if (!url.isLocalFile()) return;
    const auto path = url.toLocalFile();
    // Vecto documents and .vectoproject folders open in their own tabs; SVG keeps
    // placing into the current document like the other media.
    const QFileInfo info(path);
    if (info.isDir() || info.suffix().compare(QStringLiteral("vecto"), Qt::CaseInsensitive) == 0) {
      const auto document = launch_document(path);
      if (document.isEmpty()) return;
      documents.push_back(document);
      continue;
    }
    if (!QDir::match(vecto::ui::windows::ImageControls::place_patterns(), info.fileName())) return;
    paths.push_back(path);
  }
  event->acceptProposedAction();
  if (!documents.isEmpty()) {
    // After the drop returns, so the dragging application is not held by open prompts.
    QTimer::singleShot(0, this, [this, documents] { open_launch_documents(documents); });
  }
  if (paths.isEmpty()) return;
  auto mode = vecto::core::CreationMode::normal;
  if (event->modifiers().testFlag(Qt::ShiftModifier)) mode = vecto::core::CreationMode::child;
  else if (event->modifiers().testFlag(Qt::AltModifier)) mode = vecto::core::CreationMode::parent;
  else if (event->modifiers().testFlag(Qt::ControlModifier)) mode = vecto::core::CreationMode::sibling;
  place_media(paths,mode);
}

void VectoWindow::place_media(const QStringList& paths, vecto::core::CreationMode mode) {
  QStringList media,svgs;
  for (const auto& path : paths) {
    const auto extension = path.section('.',-1).toLower();
    // Photoshop documents import as editable layer hierarchies through the SVG import flow.
    (extension==QStringLiteral("svg") || extension==QStringLiteral("svgz") ||
     extension==QStringLiteral("psd") || extension==QStringLiteral("psb") ? svgs : media).push_back(path);
  }
  if(!media.isEmpty()) attributes_panel_->image_controls()->place_paths(media,mode);
  for(const auto& path:svgs) if(import_svg_dialog(editor_,this,path,false,mode)) {canvas_->frame_selected(1);sync_panels();}
}

}  // namespace vecto_desktop
#endif

namespace vecto_desktop {

void VectoWindow::open_launch_documents(const QStringList& files) {
  if (files.isEmpty()) return;
  if (QApplication::activeModalWidget()) {
    QTimer::singleShot(250, this, [this, files] { open_launch_documents(files); });
    return;
  }
  // An untouched Untitled start project gives way to the opened documents.
  const auto before = projects_->projects();
  const bool untouched = before.size() == 1 && before.front().path.isEmpty() && !before.front().dirty;
  const auto start = before.front().id;
  for (const auto& file : files) open_document(file);
  if (untouched) {
    const auto after = projects_->projects();
    const auto found = std::ranges::find(after, start, &ProjectController::Project::id);
    const auto index = static_cast<int>(found - after.begin());
    if (after.size() > 1 && found != after.end() && index != projects_->active()) projects_->close(index, false);
  }
  if (isMinimized()) showNormal();
  raise();
  activateWindow();
}

#ifdef _WIN32
bool VectoWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
  QStringList files;
  if (type == "windows_generic_MSG" && forwarded_documents(message, files)) {
    // Opened after the sending launch is released; it exits once this returns.
    QTimer::singleShot(0, this, [this, files] { open_launch_documents(files); });
    *result = 1;
    return true;
  }
  return QWidget::nativeEvent(type, message, result);
}
#endif

void VectoWindow::activate_manager_item(const QModelIndex& row) {
  if (!row.isValid()) return;
  const auto value = row.data(Qt::UserRole).toString();
  const auto kind = row.data(Qt::UserRole + 1).toString();
  if (kind == QStringLiteral("point-selection-tag") ||
      kind == QStringLiteral("selection-set-output") || kind == QStringLiteral("member-selection-set") ||
      kind == QStringLiteral("appearance-add-effect") || kind.endsWith(QStringLiteral("add-step")) ||
      kind == QStringLiteral("appearance-effect") || kind == QStringLiteral("style-tag")) {
    emit object_manager_->tree()->clicked(row);
    return;
  }
  if (value.isEmpty()) return;
  vecto::core::ActionResult result;
  if (kind == QStringLiteral("artboard")) {
    result = editor_.artboards.activate_artboard(vecto::core::Uuid{value.toStdString()});
    (void)editor_.session.set_selection(std::nullopt);
  } else {
    result = editor_.session.set_selection(vecto::core::Uuid{value.toStdString()});
    if (result.ok) {
      const auto* owner = editor_.session.document().owning_artboard(
          vecto::core::Uuid{value.toStdString()});
      if (owner) result = editor_.artboards.activate_artboard(owner->id);
    }
  }
  if (!result.ok) show_warning(QString::fromStdString(result.message));
  else {
    workspace_.active_panel = kind == QStringLiteral("artboard")
        ? vecto::application::Panel::attributes : vecto::application::Panel::object_manager;
    canvas_->submit_scene();
    sync_panels();
    object_manager_->tree()->scrollTo(object_manager_->tree()->currentIndex(), QAbstractItemView::PositionAtCenter);
  }
}

void VectoWindow::refresh_artboard_activation_rows() {
  auto& rows = object_manager_->tree()->hierarchyModel();
  for (int index = 0; index < rows.rowCount(); ++index) rows.refresh(rows.index(index, 0));
  attributes_panel_->artboard_controls()->refresh();
  canvas_->update_overlays();
}

void VectoWindow::inspect_added_effect() {
  const auto effect = editor_.session.selected_effect();
  if (!effect) return;
  // Activate the committed effect through the same owner/row selection path
  // as an explicit FX click, before binding its attribute controls.
  const auto result = editor_.session.select_effect(effect);
  if (!result.ok) { show_warning(QString::fromStdString(result.message)); return; }
  workspace_.active_panel = vecto::application::Panel::attributes;
  canvas_->submit_scene(); sync_panels();
  attributes_panel_->appearance_attributes()->refresh_effect_selection({*effect});
}

void VectoWindow::show_manager_effect_menu(const QModelIndex& item) {
  const vecto::core::Uuid tag{item.data(Qt::UserRole + 2).toString().toStdString()};
  const QRect row = object_manager_->tree()->visualRect(item);
  const QPoint anchor = object_manager_->tree()->viewport()->mapToGlobal(QPoint(
      hierarchy_control_x(kHierarchyNameLeft, item.data(kHierarchyDepthRole).toInt()) - 6,
      row.bottom()));
  auto* menu = new QMenu(object_manager_->tree());
  menu->setObjectName(QStringLiteral("ObjectManagerAddEffectMenu"));
  menu->setAttribute(Qt::WA_DeleteOnClose);
  const auto group_id = item.data(Qt::UserRole + 3).toString();
  std::size_t insertion = static_cast<std::size_t>(-1);
  if (!group_id.isEmpty()) {
    if (const auto* entries = editor_.session.document().effects.effect_entries(tag)) {
      const auto found = std::ranges::find(*entries, vecto::core::Uuid{group_id.toStdString()}, &vecto::core::EffectEntry::id);
      if (found != entries->end()) insertion = static_cast<std::size_t>(found - entries->begin()) + 1;
    }
  }
  std::vector<vecto::core::EffectSelection> selection;
  for (const auto& selected : object_manager_->tree()->selectedRowsInOrder()) {
    if (selected.data(Qt::UserRole + 1).toString() != QStringLiteral("appearance-effect")) continue;
    const vecto::core::Uuid selected_tag{selected.data(Qt::UserRole + 2).toString().toStdString()};
    const auto* style = editor_.session.document().appearance.find_style_tag(tag);
    if (style && selected_tag == style->definition) selection.push_back({style->definition,
        vecto::core::Uuid{selected.data(Qt::UserRole).toString().toStdString()}});
  }
  // A group's own + Effect row adds inside that group, so a selected group must not
  // turn FX Group into a sibling of it.
  if (const auto* entries = editor_.session.document().effects.effect_entries(tag);
      entries && !group_id.isEmpty() && selection.size() == 1) {
    const auto found = std::ranges::find(*entries, selection.front().effect, &vecto::core::EffectEntry::id);
    if (found != entries->end() && found->type == vecto::core::EffectType::group) selection.clear();
  }
  vecto::ui::windows::populate_effect_menu(menu, [this, tag, insertion, selection](vecto::core::EffectType type) {
        const auto finished = canvas_->finish_text_edit_for_external_action();
        if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
        const auto result = editor_.effects.add_effect(tag, type, insertion, selection, true);
        if (!result.ok) { show_warning(QString::fromStdString(result.message)); return; }
        inspect_added_effect();
  }, QStringLiteral("Appearance"), QStringLiteral("Appearance"),
  vecto::ui::windows::effect_menu_preview(editor_, [this, tag, insertion, selection](vecto::core::EffectType type) {
    return editor_.effects.begin_effect_preview(tag, type, insertion, selection, true);
  }, [this] { canvas_->submit_scene(); }));
  vecto::ui::windows::configure_audio_category(*menu, this, editor_,
      [this] { canvas_->submit_scene(); sync_panels(); }, [this](QString message) { show_warning(message); });
  menu->popup(anchor);
}

namespace {
bool is_input_control(QWidget* widget) {
  while (widget->focusProxy()) widget = widget->focusProxy();
  return qobject_cast<QAbstractButton*>(widget) || qobject_cast<QLineEdit*>(widget) ||
      qobject_cast<QAbstractSpinBox*>(widget) || qobject_cast<QComboBox*>(widget) ||
      qobject_cast<QAbstractSlider*>(widget) || qobject_cast<QTextEdit*>(widget) ||
      qobject_cast<QPlainTextEdit*>(widget) || dynamic_cast<vecto::ui::windows::TimelinePowerSlider*>(widget) ||
      widget->property("vectoTextEntry").toBool();
}

bool is_modifier_key(int key) {
  return key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta ||
      key == Qt::Key_AltGr;
}
}  // namespace

void VectoWindow::track_held_key(QEvent* event) {
  if (event->type() == QEvent::ApplicationDeactivate) { held_keys_.clear(); return; }
  if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease) return;
  const auto* key = static_cast<QKeyEvent*>(event);
  if (key->isAutoRepeat() || is_modifier_key(key->key())) return;
  // key() follows the modifiers at each event (X11, macOS), so press and release can disagree.
  // Cocoa reports no scan code; its virtual key is per physical key.
  const int physical = key->nativeScanCode()     ? static_cast<int>(key->nativeScanCode())
                       : key->nativeVirtualKey() ? static_cast<int>(key->nativeVirtualKey())
                                                 : key->key();
  if (event->type() == QEvent::KeyPress) held_keys_.insert(physical);
  else held_keys_.remove(physical);
}

void VectoWindow::focus_hovered_panel(QWidget* widget) {
  if (!canvas_) return;
  const auto contains = [widget](QWidget* region) { return region && (region == widget || region->isAncestorOf(widget)); };
  QWidget* region = nullptr;
  // The Color Mixer belongs to the Paint Brush: hovering it keeps the canvas's
  // keys (hold C samples, tool shortcuts) live.
  const bool mixer = color_mixer_ && contains(color_mixer_);
  if (contains(canvas_) || mixer) region = canvas_;
  else if (contains(object_manager_->tree())) region = object_manager_->tree();
  else if (timeline_ && contains(timeline_->transport())) region = timeline_->transport();
  auto* focus = QApplication::focusWidget();
  // typing_context() releases Xsheet cells while a modifier is held; hover must not.
  if (!region || !held_keys_.isEmpty() || !widget->isActiveWindow() || vecto::ui::TabletInput::buttons() != Qt::NoButton ||
      QApplication::activePopupWidget() || QApplication::activeModalWidget() || QWidget::keyboardGrabber() ||
      QWidget::mouseGrabber() || typing_context() || ime_composing_ || editor_.session.text_edit() ||
      (focus && focus->property("vectoTextEntry").toBool()))
    return;
  if (mixer) {
    if (focus != canvas_) canvas_->setFocus(Qt::MouseFocusReason);
    return;
  }
  for (auto* target = widget; target; target = target->parentWidget()) {
    if ((target->focusPolicy() & Qt::ClickFocus) && target->isEnabled() && !is_input_control(target)) {
      // MouseFocusReason keeps item views from making their first row current.
      if (focus != target && !target->isAncestorOf(focus)) target->setFocus(Qt::MouseFocusReason);
      return;
    }
    if (target == region) return;
  }
}

}  // namespace vecto_desktop
#include "hierarchy_audio_fx.hpp"
