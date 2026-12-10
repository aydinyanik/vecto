#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QPoint>
#include <QtCore/QTimer>
#include <QtCore/QRect>
#include <array>
#include <functional>

class QMainWindow;
class QDockWidget;
class QPushButton;
class QRubberBand;
class QWidget;

namespace vecto::ui::windows {
class TimelinePanel;
class EditorDockChrome;

// Owns presentation hosts only; the TimelinePanel retains editing state and callbacks.
class TimelineEditorDocks final : public QObject {
 public:
  enum class Place { Bottom, Left, InnerRight, OuterRight, Floating };
  // Dope Sheet, F-curves, Node Graph, Clips, Xsheet and Storyboard.
  static constexpr int kEditorCount = 6;
  TimelineEditorDocks(TimelinePanel& panel, QMainWindow& workspace,
                      std::function<void()> edited);
  ~TimelineEditorDocks() override;
  void moveEditor(int index, Place place, QPoint position = {});
  void arrange();
  bool detached(int index) const;
  int focusedEditor() const;
  bool owns(const QWidget* widget) const;
  void activate(int index);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  QWidget* page(int index);
  void attach(int index);
  void returnHome(int index);
  void bindHandle(QPushButton* button, int index);
  void menu(int index, QWidget* anchor, QPoint position);
  Place target(QPoint position, QRect* preview) const;
  void cancelDrag();
  TimelinePanel& panel_;
  QMainWindow& workspace_;
  std::function<void()> edited_;
  std::array<QPointer<QDockWidget>, kEditorCount> docks_;
  std::array<bool, kEditorCount> detached_{};
  std::array<QPointer<EditorDockChrome>, kEditorCount> chrome_;
  QPointer<QWidget> dope_body_;
  QPointer<QRubberBand> preview_;
  QPointer<QPushButton> pressed_;
  QPoint origin_;
  QPoint grab_offset_;
  int drag_index_{-1};
  bool dragging_{};
  bool arranging_{};
  QTimer save_timer_;
};
} // namespace vecto::ui::windows
