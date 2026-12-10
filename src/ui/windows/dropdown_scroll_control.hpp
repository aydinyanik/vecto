#pragma once
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
// Keep Qt's own item view, selection, keyboard navigation and scrollbar. These
// retained edge controls provide the same scrolling without a wheel or click.
class DropdownScrollButton final : public QToolButton {
 public:
  DropdownScrollButton(QAbstractItemView* view, Qt::ArrowType arrow, QWidget* parent);
 protected:
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void hideEvent(QHideEvent* event) override;
 private:
  void scroll();
  QPointer<QAbstractItemView> view_;
  QAbstractSlider::SliderAction action_;
  QTimer timer_{this};
};

class DropdownScrollControl final : public QObject {
 public:
  explicit DropdownScrollControl(QComboBox* combo);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  void attachView();
  // Every combo box carries this control: its buttons are built when the popup first opens.
  void ensureButtons();
  void refresh();
  QComboBox* combo_;
  QPointer<QAbstractItemView> view_;
  QPointer<DropdownScrollButton> up_, down_;
};
} // namespace vecto::ui::windows
