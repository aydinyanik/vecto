#pragma once

#include "ui_icons.hpp"
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QWheelEvent>
#include <cstdint>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QStyleOptionComboBox>
#include <QtWidgets/QStyleOptionToolButton>
#include <QtWidgets/QStylePainter>
#include <QtWidgets/QToolButton>
#include <functional>

namespace vecto::ui::windows {

void paint_typography_value(QPainter& painter, const QWidget& widget,
                                  const QString& label, const QString& value);

class TypographyFamilyButton final : public QToolButton {
 public:
  TypographyFamilyButton(bool compact,QWidget* parent);
  QSize sizeHint() const override;
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  bool compact_{};
};

// Qt owns popup focus/activation; dismissal is deferred because Qt may hide its
// popup before emitting activated. That permits one accepted transaction rather
// than cancelling/reapplying the hovered value on every click.
class TypographyComboBox final : public QComboBox {
 public:
  TypographyComboBox(QString inline_label,QWidget* parent);
  std::function<bool()> begin;
  std::function<void(int)> preview;
  std::function<void()> cancel;
  std::function<void()> dismissed;
  bool preview_open() const;
  void showPopup() override;
  void hidePopup() override;
 protected:
  void paintEvent(QPaintEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
 private:
  QString label_;
  std::uint64_t serial_{};
  bool open_{},accepted_{};
};
} // namespace vecto::ui::windows
