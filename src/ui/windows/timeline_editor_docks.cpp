#include "timeline_editor_docks.hpp"
#include "timeline_panel.hpp"
#include "editor_dock_chrome.hpp"
#include "xsheet_view.hpp"
#include "storyboard_view.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "../tablet_input.hpp"
#include <QtGui/QCloseEvent>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QMenu>
#include <QtWidgets/QRubberBand>

namespace vecto::ui::windows {
namespace {
constexpr const char* ids[]{"timelineDopeSheetButton", "timelineFCurveButton",
    "timelineNodeGraphButton", "timelineClipsButton", "timelineXsheetButton", "timelineStoryboardButton"};
constexpr const char* names[]{"Dope Sheet", "F-curves", "Node Graph", "Clips", "Xsheet", "Storyboard"};
constexpr int kDragDistance = 10;
void hideTitle(QDockWidget* dock) {
  auto* title = new QWidget(dock);
  title->setFixedHeight(0);
  dock->setTitleBarWidget(title);
}
}

TimelineEditorDocks::TimelineEditorDocks(TimelinePanel& panel, QMainWindow& workspace,
    std::function<void()> edited)
    : QObject(&panel), panel_(panel), workspace_(workspace), edited_(std::move(edited)),
      dope_body_(panel.splitter_->parentWidget()),
      preview_(new QRubberBand(QRubberBand::Rectangle, workspace.window())) {
  panel_.editor_docks_ = this;
  // The desktop reparents this rail into its manually positioned gutter. Keep
  // its minimum extent in sync when detached editors hide or restore buttons.
  panel_.mode_rail_->layout()->setSizeConstraint(QLayout::SetMinimumSize);
  save_timer_.setSingleShot(true);
  save_timer_.setInterval(250);
  connect(&save_timer_, &QTimer::timeout, this, [this] { if (edited_) edited_(); });
  // A positioned child surface, not a Wayland top-level whose placement belongs
  // to the compositor. Native stacking keeps the outline above the Skia canvas.
  preview_->setObjectName(QStringLiteral("editorDockPreview"));
  preview_->setAttribute(Qt::WA_NativeWindow);
  preview_->setAttribute(Qt::WA_ShowWithoutActivating);
  preview_->setAttribute(Qt::WA_TransparentForMouseEvents);
  for (int i = 0; i < kEditorCount; ++i) {
    auto* dock = new QDockWidget(QString::fromLatin1(names[i]), &workspace);
    docks_[i] = dock;
    dock->setObjectName(QStringLiteral("timelineEditorDock%1").arg(i));
    dock->setProperty("timelineEditorDock", true);
    dock->setMinimumSize(240, 160);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetFloatable);
    hideTitle(dock);
    auto* content = new QWidget(dock);
    content->setProperty("workspacePanelContent", true);
    content->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QVBoxLayout(content);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    dock->setWidget(content);
    workspace.addDockWidget(Qt::LeftDockWidgetArea, dock);
    dock->hide();
    dock->installEventFilter(this);
    connect(dock, &QDockWidget::topLevelChanged, this, [dock](bool floating) {
      if (floating && dock->windowType() != Qt::Window) {
        const bool visible = !dock->isHidden();
        dock->setWindowFlags((dock->windowFlags() & ~Qt::WindowType_Mask) | Qt::Window | Qt::FramelessWindowHint);
        if (visible) dock->show();
      }
    });
    connect(dock, &QDockWidget::visibilityChanged, this, [this, i](bool) {
      // restoreState emits intermediate visibility changes, including for closed
      // floating docks. Reconcile the final explicit state after restore ends.
      QTimer::singleShot(0, this, [this, i] {
        if (!docks_[i]) return;
        if (docks_[i]->isHidden()) { if (detached_[i]) returnHome(i); }
        else if (!detached_[i]) { attach(i); arrange(); }
      });
    });
    bindHandle(panel.mode_rail_->findChild<QPushButton*>(QString::fromLatin1(ids[i])), i);
  }
  qApp->installEventFilter(this);
}

TimelineEditorDocks::~TimelineEditorDocks() {
  panel_.editor_docks_ = nullptr;
  delete preview_.data();
  for (const auto& dock : docks_) if (dock) disconnect(dock, nullptr, this, nullptr);
}

void TimelineEditorDocks::bindHandle(QPushButton* button, int index) {
  button->setProperty("timelineEditorIndex", index);
  ui::TabletInput::enable_mouse_capture(*button);
  bind_attribute_help(button, QStringLiteral("TimelineEditorDocking"));
  button->setToolTip(QString::fromLatin1(names[index]) + QStringLiteral(" — ") +
                     attribute_tooltip(QStringLiteral("TimelineEditorDocking")));
  button->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(button, &QWidget::customContextMenuRequested, this,
      [this, button, index](QPoint p) { menu(index, button, button->mapToGlobal(p)); });
  connect(button, &QPushButton::clicked, this, [this, index] { activate(index); });
}

QWidget* TimelineEditorDocks::page(int index) {
  if (index == 0) return dope_body_;
  if (index == 1) return panel_.curves_;
  if (index == 2) { panel_.ensure_node_graph(); return panel_.node_graph_; }
  if (index == 3) { panel_.ensure_clips(); return panel_.clips_; }
  if (index == 4) { panel_.ensure_xsheet(); return panel_.xsheet_; }
  panel_.ensure_storyboard(); return panel_.storyboard_;
}

bool TimelineEditorDocks::detached(int index) const { return detached_[index]; }

int TimelineEditorDocks::focusedEditor() const {
  const auto* focus = QApplication::focusWidget();
  for (int i = 0; i < kEditorCount; ++i)
    if (docks_[i] && focus && (focus == docks_[i] || docks_[i]->isAncestorOf(focus))) return i;
  return panel_.mode_->currentIndex();
}

bool TimelineEditorDocks::owns(const QWidget* widget) const {
  for (const auto& dock : docks_) if (dock && (dock == widget || dock->isAncestorOf(widget))) return true;
  return false;
}

void TimelineEditorDocks::attach(int index) {
  detached_[index] = true;
  panel_.track_model_valid_ = false;
  // F-curves normally live in the Dope Sheet's shared track splitter. Keep the
  // curve canvas independent when either editor leaves that shared bottom host.
  if (index == 0 && !detached_[1]) panel_.body_row_->addWidget(panel_.curves_, 1);
  auto* editor = page(index);
  docks_[index]->widget()->layout()->addWidget(editor);
  if (!chrome_[index]) {
    chrome_[index] = new EditorDockChrome(*docks_[index], *editor, index >= 1 && index <= 3);
    bindHandle(chrome_[index]->grip(), index);
  }
  chrome_[index]->attach();
  editor->show();
}

void TimelineEditorDocks::returnHome(int index) {
  if (!detached_[index]) return;
  detached_[index] = false;
  if (chrome_[index]) chrome_[index]->restore();
  panel_.body_row_->addWidget(page(index), 1);
  docks_[index]->hide();
  panel_.mode_->setCurrentIndex(index);
  arrange();
  panel_.track_model_valid_ = false;
  panel_.refresh();
  if (edited_) edited_();
}

void TimelineEditorDocks::arrange() {
  if (arranging_) return;
  arranging_ = true;
  int first_available = -1;
  for (int i = 0; i < kEditorCount; ++i) {
    panel_.mode_rail_->findChild<QPushButton*>(QString::fromLatin1(ids[i]))->setVisible(!detached_[i]);
    if (!detached_[i] && first_available < 0) first_available = i;
  }
  panel_.mode_rail_->setVisible(first_available >= 0);
  if (first_available >= 0 && detached_[panel_.mode_->currentIndex()])
    panel_.mode_->setCurrentIndex(first_available);
  const int active = panel_.mode_->currentIndex();
  if (!detached_[1] && !detached_[0]) {
    if (panel_.key_stack_->indexOf(panel_.curves_) < 0) panel_.key_stack_->addWidget(panel_.curves_);
    panel_.key_stack_->setCurrentIndex(active == 1 ? 1 : 0);
  } else {
    if (!detached_[1] && panel_.curves_->parentWidget() != panel_.editor_body_)
      panel_.body_row_->addWidget(panel_.curves_, 1);
    panel_.key_stack_->setCurrentIndex(0);
    panel_.curves_->setVisible(detached_[1] || active == 1);
  }
  dope_body_->setVisible(detached_[0] || active == 0 || (active == 1 && !detached_[0] && !detached_[1]));
  if (panel_.node_graph_) panel_.node_graph_->setVisible(detached_[2] || active == 2);
  if (panel_.clips_) panel_.clips_->setVisible(detached_[3] || active == 3);
  if (panel_.xsheet_) panel_.xsheet_->setVisible(detached_[4] || active == 4);
  if (panel_.storyboard_) panel_.storyboard_->setVisible(detached_[5] || active == 5);
  arranging_ = false;
}

void TimelineEditorDocks::activate(int index) {
  if (!detached_[index]) return;
  if (docks_[index]->isMinimized()) docks_[index]->showNormal();
  docks_[index]->show();
  docks_[index]->raise();
  docks_[index]->activateWindow();
  page(index)->setFocus(Qt::OtherFocusReason);
}

void TimelineEditorDocks::moveEditor(int index, Place place, QPoint position) {
  if (place == Place::Bottom) { returnHome(index); return; }
  auto* dock = docks_[index].data();
  if (place == Place::Floating && detached_[index] && dock->isFloating()) {
    // Programmatic placement; interactive floating movement uses WindowHeader.
    dock->move(position);
    return;
  }
  if (!detached_[index]) attach(index);
  dock->setFloating(false);
  workspace_.removeDockWidget(dock);
  if (place == Place::InnerRight) {
    auto* anchor = workspace_.findChild<QDockWidget*>(QStringLiteral("canvasRightRailTarget"));
    if (anchor) {
      anchor->show();
      workspace_.splitDockWidget(anchor, dock, Qt::Horizontal);
      anchor->hide();
    } else workspace_.addDockWidget(Qt::RightDockWidgetArea, dock, Qt::Horizontal);
  } else workspace_.addDockWidget(place == Place::Left ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea,
                                  dock, Qt::Horizontal);
  dock->show();
  if (place == Place::Floating) {
    dock->setFloating(true);
    dock->resize(720, 480);
    dock->move(position.isNull() ? workspace_.mapToGlobal(QPoint(80, 80)) : position);
  } else workspace_.resizeDocks({dock}, {360}, Qt::Horizontal);
  arrange();
  panel_.track_model_valid_ = false;
  panel_.refresh();
  if (edited_) edited_();
}

void TimelineEditorDocks::menu(int index, QWidget* anchor, QPoint position) {
  QMenu menu(anchor);
  menu.setToolTipsVisible(true);
  const std::pair<const char*, Place> options[]{
      {"Return to Bottom", Place::Bottom}, {"Dock Left", Place::Left},
      {"Dock Left of Right Panel", Place::InnerRight}, {"Dock Right of Right Panel", Place::OuterRight},
      {"Float", Place::Floating}};
  for (const auto& [text, place] : options) {
    auto* action = menu.addAction(QString::fromLatin1(text));
    action->setToolTip(attribute_tooltip(QStringLiteral("TimelineEditorDocking")));
    connect(action, &QAction::triggered, this, [this, index, place, position] { moveEditor(index, place, position); });
  }
  append_attribute_help(menu, anchor);
  menu.exec(position);
}

TimelineEditorDocks::Place TimelineEditorDocks::target(QPoint position, QRect* preview) const {
  const QRect bounds(workspace_.mapToGlobal(QPoint()), workspace_.size());
  const QRect center(workspace_.centralWidget()->mapToGlobal(QPoint()), workspace_.centralWidget()->size());
  const QRect bottom(panel_.mapToGlobal(QPoint()), panel_.size());
  if (panel_.isVisible() && bottom.contains(position)) { *preview = bottom; return Place::Bottom; }
  if (bounds.contains(position)) {
    if (position.x() <= bounds.left() + 64) {
      *preview = QRect(bounds.topLeft(), QSize(320, bounds.height())); return Place::Left;
    }
    if (position.x() >= bounds.right() - 64) {
      *preview = QRect(bounds.right() - 319, bounds.top(), 320, bounds.height()); return Place::OuterRight;
    }
    if (std::abs(position.x() - center.right()) <= 64) {
      *preview = QRect(center.right() - 319, bounds.top(), 320, bounds.height()); return Place::InnerRight;
    }
  }
  *preview = {}; return Place::Floating;
}

void TimelineEditorDocks::cancelDrag() {
  if (pressed_) pressed_->setDown(false);
  pressed_.clear();
  drag_index_ = -1;
  dragging_ = false;
  preview_->hide();
}

bool TimelineEditorDocks::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Move || event->type() == QEvent::Resize) {
    for (int i = 0; i < kEditorCount; ++i)
      if (watched == docks_[i] && detached_[i]) save_timer_.start();
  }
  if (event->type() == QEvent::KeyPress) {
    for (const auto& dock : docks_) if (watched == dock && !DrawingFlip::typing(QApplication::focusWidget())) {
      panel_.keyPressEvent(static_cast<QKeyEvent*>(event));
      return event->isAccepted();
    }
  }
  if (event->type() == QEvent::Close) {
    for (int i = 0; i < kEditorCount; ++i) if (watched == docks_[i]) {
      returnHome(i); event->ignore(); return true;
    }
  }
  if (pressed_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    cancelDrag(); return true;
  }
  auto* button = qobject_cast<QPushButton*>(watched);
  if (!button || !button->property("timelineEditorIndex").isValid() ||
      (!panel_.mode_rail_->isAncestorOf(button) && !owns(button))) return false;
  // Grips always place editors, including floating ones. Empty header space
  // owns native window movement separately, so Wayland cannot swallow this drop.
  // Shared tablet routing delivers mouse gestures to these capture-enabled buttons.
  if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      pressed_ = button; origin_ = mouse->globalPosition().toPoint();
      drag_index_ = button->property("timelineEditorIndex").toInt();
      grab_offset_ = detached_[drag_index_]
          ? origin_ - docks_[drag_index_]->frameGeometry().topLeft()
          : mouse->position().toPoint();
    }
  } else if (event->type() == QEvent::MouseMove && pressed_ == button) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const auto position = mouse->globalPosition().toPoint();
    const auto delta = position - origin_;
    if (!dragging_ && QPoint::dotProduct(delta, delta) < kDragDistance * kDragDistance) return false;
    dragging_ = true;
    button->setDown(false);
    QRect geometry;
    (void)target(position, &geometry);
    if (geometry.isEmpty()) preview_->hide();
    else {
      preview_->setGeometry(QRect(preview_->parentWidget()->mapFromGlobal(geometry.topLeft()), geometry.size()));
      preview_->show(); preview_->raise();
    }
    return true;
  } else if (event->type() == QEvent::MouseButtonRelease && pressed_ == button) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton) return false;
    const bool commit = dragging_;
    const int index = drag_index_;
    QRect geometry;
    const auto place = target(mouse->globalPosition().toPoint(), &geometry);
    const auto floating_position = mouse->globalPosition().toPoint() - grab_offset_;
    if (commit) cancelDrag(); else { pressed_.clear(); drag_index_ = -1; }
    if (commit) { moveEditor(index, place, floating_position); return true; }
  }
  return false;
}
} // namespace vecto::ui::windows
