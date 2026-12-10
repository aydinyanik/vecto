#pragma once

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QScopedValueRollback>
#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QRegion>
#include <QtWidgets/QApplication>
#include <QtWidgets/QStyle>
#include <QtWidgets/QWidget>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vecto::ui::windows {

// Disposable UI only. A child overlay cannot composite over the native DComp
// canvas. The owned tool window clips painting/input to a logical-pixel ring;
// a platform may still allocate a viewport-sized layered backing store.
class CanvasAutoKeyBorder final : public QWidget, public QAbstractNativeEventFilter {
 public:
  explicit CanvasAutoKeyBorder(QWidget* canvas);

  ~CanvasAutoKeyBorder() override;

  // `reminder` draws the cyan Setup Mode variant instead of the red Auto Key one;
  // Setup Mode never keys Bones, so it takes the Auto Key border's place.
  // Isolation uses blue on this same platform-safe surface while the view is filtered.
  void sync(bool enabled, bool reminder = false, bool isolation = false);

 protected:
  void paintEvent(QPaintEvent*) override;

  void hideEvent(QHideEvent* event) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

  bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override;

 private:
  bool host_visible() const;

  bool animate_enabled() const;

  void watch_hosts();

  void schedule_refresh();

  void refresh();

  QPointer<QWidget> canvas_;
  QTimer animation_;
  std::vector<QPointer<QWidget>> hosts_;
  QRegion ring_;
  qreal phase_{};
  bool enabled_{}, reminder_{}, isolation_{};
  bool hosts_dirty_{};
  bool refresh_pending_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
