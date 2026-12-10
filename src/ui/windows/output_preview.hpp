#pragma once
#include "ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <QtGui/QImage>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Completed, encoded output inspection only. Never evaluates or renders artwork.
// Sequence transport/cache policy will extend this same surface in OUTPUT-003.
class OutputPreview final : public QWidget {
 public:
  explicit OutputPreview(QWidget* parent=nullptr) : QWidget(parent) {
    setMinimumSize(240,180);
    setAccessibleName(QStringLiteral("Completed sRGB PNG preview, fit"));
  }
  QSize sizeHint() const override { return {480,280}; }
  void setImage(QImage image) {
    image_=std::move(image); message_.clear(); setProperty("outputHasImage",!image_.isNull()); update();
  }
  void setMessage(QString message) {
    image_={}; message_=std::move(message); setProperty("outputHasImage",false); update();
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen); painter.setBrush(neutral_theme_color(QColor("#15191C")));
    const qreal radius = ui_corner_radius(4, this);
    painter.drawRoundedRect(QRectF(rect()),radius,radius);
    if(image_.isNull()) {
      painter.setPen(palette().windowText().color()); painter.drawText(rect(),Qt::AlignCenter|Qt::TextWordWrap,message_); return;
    }
    auto size=image_.size();size.scale(this->size(),Qt::KeepAspectRatio);
    const QRect destination((width()-size.width())/2,(height()-size.height())/2,size.width(),size.height());
    painter.setClipRect(destination);
    for(int y=destination.top();y<=destination.bottom();y+=12)
      for(int x=destination.left();x<=destination.right();x+=12)
        painter.fillRect(QRect(x,y,12,12),((x-destination.left())/12+(y-destination.top())/12)%2?QColor("#404040"):QColor("#303030"));
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(destination,image_);
  }
 private:
  QImage image_;
  QString message_{QStringLiteral("No completed output")};
};
} // namespace vecto::ui::windows
