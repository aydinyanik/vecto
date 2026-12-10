#pragma once

#include <QtCore/QEvent>
#include <QtGui/QAction>
#include <QtGui/QGuiApplication>
#include <QtGui/QHideEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

class PrimitiveCatalogPopup final : public QFrame {
 public:
  PrimitiveCatalogPopup(QAction* rectangle, QAction* background, const std::array<QAction*, 29>& primitives,
                        QWidget* parent = nullptr);

  void setClosedCallback(std::function<void()> callback);
  void setActivationCallback(std::function<void(QAction*, Qt::KeyboardModifiers)> callback);

  void showBeside(QWidget* anchor);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

  void mouseReleaseEvent(QMouseEvent* event) override;

  void hideEvent(QHideEvent* event) override;

 private:
  void activate(QToolButton* button, Qt::KeyboardModifiers modifiers);

  static QVBoxLayout* make_column();

  void add_section(QVBoxLayout* layout, QString title,
                   std::initializer_list<QAction*> actions);

  std::function<void()> closed_;
  std::function<void(QAction*, Qt::KeyboardModifiers)> activated_;
  std::vector<std::pair<QToolButton*, QAction*>> entries_;
};

}  // namespace vecto::ui::windows
