#pragma once

#include "ui_icons.hpp"

#include <QtGui/QPainter>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <utility>

namespace vecto::ui::windows {

class PanelHeader final : public QWidget {
 public:
  PanelHeader(QStringView icon, QString text, QWidget* parent = nullptr);

  void setText(QString text);

  [[nodiscard]] const QString& text() const noexcept;
  [[nodiscard]] const QString& iconName() const noexcept;

  [[nodiscard]] QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  QString icon_;
  QString text_;
};

}  // namespace vecto::ui::windows
