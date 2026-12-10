#pragma once

#include "slice005_controls.hpp"
#include "ui_theme.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFrame>
#include <QtWidgets/QScrollArea>
#include <QtGui/QScreen>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::ui::windows {

class AppearanceDragScrollArea final : public QScrollArea {
 public:
  explicit AppearanceDragScrollArea(QWidget* parent = nullptr);

  void setDragSurface(QWidget* surface);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  static QPoint mouseGlobalPosition(QEvent* event);

  void setDragCursor(bool visible, bool closed);

  QPointer<QWidget> drag_surface_;
  double press_y_{};
  int initial_scroll_{};
  bool dragging_{};
  bool drag_cursor_visible_{};
};

class AppearanceSettingsPopover final : public QFrame {
 public:
  AppearanceSettingsPopover(core::EditorServices& editor, std::function<void()> changed,
                             std::function<void()> preview,
                             std::function<void(QString)> failed,
                             Slice005Controls::GradientSampleRequest gradient_sample,
                             QWidget* parent = nullptr,
                             Slice005Controls::ObjectReferenceLookup object_reference_lookup = {},
                             const std::function<void(const QString&)>& progress = {});

  void showBelow(QWidget& anchor, core::AppearanceEntryKind kind);

  void refresh();

  void set_inspect_requested(std::function<void(core::Uuid)> callback);

  void set_entry_selection_changed(Slice005Controls::EntrySelectionChanged callback);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

  void keyPressEvent(QKeyEvent* event) override;

 private:
  void fitToContent();
  // The settings duplicate the Appearance inspector, so they are built on first
  // use or by idle time after startup, not while the application starts.
  Slice005Controls& controls();

  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  Slice005Controls::GradientSampleRequest gradient_sample_;
  Slice005Controls::ObjectReferenceLookup object_reference_lookup_;
  std::function<void(core::Uuid)> inspect_requested_;
  Slice005Controls::EntrySelectionChanged entry_selection_changed_;
  AppearanceDragScrollArea* scroll_{};
  Slice005Controls* controls_{};
  bool refit_pending_{};
};

}  // namespace vecto::ui::windows
