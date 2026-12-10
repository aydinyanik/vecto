#pragma once
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QProgressBar>
#include "ui_theme_colors.hpp"
#include <algorithm>

namespace vecto::ui::windows {
// Retain Qt's progress value/accessibility; paint the label inside the fill
// rather than in the center of the entire track.
class OutputProgressBar final : public QProgressBar {
 public:
  explicit OutputProgressBar(QWidget* parent) : QProgressBar(parent) {
    setObjectName("OutputProgress"); setAccessibleName(QStringLiteral("Render progress"));
    setRange(0,1000); setValue(0); setFormat(QStringLiteral("%p%"));
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  }
  QSize sizeHint() const override { return {180,fontMetrics().height()+10}; }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
    const QRectF track(rect());
    const double fraction=std::clamp(double(value()-minimum())/std::max(1,maximum()-minimum()),0.,1.);
    QRectF fill=track; fill.setWidth(track.width()*fraction);
    painter.setPen(Qt::NoPen); painter.setBrush(QColor("#151515"));
    const qreal radius=ui_corner_radius(6,this);
    painter.drawRoundedRect(track,radius,radius);
    QPainterPath filled;
    if(fill.width()>0) {
      filled.addRoundedRect(fill,std::min(radius,fill.width()/2),radius);
      painter.fillPath(filled,QColor("#4CAF70"));
    }
    // At the very beginning, keep the label legible until the fill can hold it.
    // Clip the two text colors at the fill edge so both backgrounds retain contrast.
    QRectF label=track;
    label.setWidth(std::max(fill.width(),double(fontMetrics().horizontalAdvance(text())+12)));
    painter.setPen(QColor("#D8D8D8")); painter.drawText(label,Qt::AlignCenter,text());
    painter.setClipPath(filled);
    painter.setPen(QColor("#102015")); painter.drawText(label,Qt::AlignCenter,text());
  }
};
} // namespace vecto::ui::windows
