#include "vecto_wordmark.hpp"

#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

VectoWordmark::VectoWordmark(QWidget* parent)
  : QLabel(parent) {
  setObjectName(QStringLiteral("vectoWordmark"));
  setAccessibleName(QStringLiteral("Vecto"));
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setFixedSize(65, 28);
}

const QPainterPath& vecto_wordmark_outline() {
  // Exact outlines from assets/app/brand/vecto-wordmark.svg.
  static const QPainterPath letters = [] {
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);

    // V
    path.moveTo(8, 0);
    path.cubicTo(5.2272945, 0.000088, 2.6523003, 1.4357341, 1.194518, 3.7942858);
    path.cubicTo(-0.2632643, 6.1528376, -0.3959846, 9.0980134, 0.84375, 11.578125);
    path.lineTo(32.84375, 75.578125);
    path.cubicTo(34.1989752, 78.2887968, 36.9694263, 80.0010923, 40, 80.0010923);
    path.cubicTo(43.0305737, 80.0010923, 45.8010248, 78.2887968, 47.15625, 75.578125);
    path.lineTo(79.15625, 11.578125);
    path.cubicTo(80.3959846, 9.0980134, 80.2632643, 6.1528376, 78.805482, 3.7942858);
    path.cubicTo(77.3476997, 1.4357341, 74.7727055, 0.000088, 72, 0);
    path.lineTo(8, 0);
    path.closeSubpath();

    // E
    path.moveTo(109, 0);
    path.cubicTo(100.69, 0, 94, 6.69, 94, 15);
    path.cubicTo(94, 23.31, 100.69, 30, 109, 30);
    path.lineTo(145, 30);
    path.cubicTo(153.31, 30, 160, 23.31, 160, 15);
    path.cubicTo(160, 6.69, 153.31, 0, 145, 0);
    path.lineTo(109, 0);
    path.closeSubpath();
    path.moveTo(109, 50);
    path.cubicTo(100.69, 50, 94, 56.69, 94, 65);
    path.cubicTo(94, 73.31, 100.69, 80, 109, 80);
    path.lineTo(145, 80);
    path.cubicTo(153.31, 80, 160, 73.31, 160, 65);
    path.cubicTo(160, 56.69, 153.31, 50, 145, 50);
    path.lineTo(109, 50);
    path.closeSubpath();

    // C
    path.moveTo(202.48633, 2.2447917);
    path.cubicTo(201.4015068, 2.2113406, 200.3212194, 2.3989567, 199.3112, 2.796224);
    path.cubicTo(177.96604, 11.200353, 168.01737, 36.130518, 177.71224, 56.921224);
    path.cubicTo(187.40711, 77.71193, 212.8996, 86.115936, 233.05794, 75.166667);
    path.cubicTo(236.0008068, 73.5671945, 237.6358824, 70.3038971, 237.1553069, 66.9891084);
    path.cubicTo(236.6747314, 63.6743196, 234.1802345, 61.0097245, 230.9043, 60.311849);
    path.cubicTo(209.89726, 55.841723, 199.22724, 32.959803, 209.30599, 13.994141);
    path.cubicTo(210.6022491, 11.553069, 210.5468027, 8.6158345, 209.1593394, 6.2254233);
    path.cubicTo(207.771876, 3.8350121, 205.2489122, 2.3299956, 202.48633, 2.2447917);
    path.closeSubpath();

    // T
    path.moveTo(260, 0);
    path.cubicTo(255.581722, 0, 252, 3.581722, 252, 8);
    path.lineTo(252, 22);
    path.cubicTo(252, 26.418278, 255.581722, 30, 260, 30);
    path.lineTo(269, 30);
    path.cubicTo(272.3137085, 30, 275, 32.6862915, 275, 36);
    path.lineTo(275, 72);
    path.cubicTo(275, 76.418278, 278.581722, 80, 283, 80);
    path.lineTo(297, 80);
    path.cubicTo(301.418278, 80, 305, 76.418278, 305, 72);
    path.lineTo(305, 36);
    path.cubicTo(305, 32.6862915, 307.6862915, 30, 311, 30);
    path.lineTo(320, 30);
    path.cubicTo(324.418278, 30, 328, 26.418278, 328, 22);
    path.lineTo(328, 8);
    path.cubicTo(328, 3.581722, 324.418278, 0, 320, 0);
    path.lineTo(260, 0);
    path.closeSubpath();

    // O
    path.moveTo(382, 0);
    path.cubicTo(359.90861, 0, 342, 17.90861, 342, 40);
    path.cubicTo(342, 62.09139, 359.90861, 80, 382, 80);
    path.cubicTo(404.09139, 80, 422, 62.09139, 422, 40);
    path.cubicTo(422, 17.90861, 404.09139, 0, 382, 0);
    path.closeSubpath();
    return path;
  }();
  return letters;
}

void VectoWordmark::paintEvent(QPaintEvent*) {
  // Like the shared UI icons, paint vectors at the current UI/DPI scale.
  const auto& outline = vecto_wordmark_outline();
  const auto bounds = outline.boundingRect();
  const qreal scale = 12.0 / bounds.height();
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.translate((width() - bounds.width() * scale) / 2.0,
                    (height() - bounds.height() * scale) / 2.0);
  painter.scale(scale, scale);
  painter.translate(-bounds.topLeft());
  painter.fillPath(outline, theme_color(QColor("#888888")));
}

}  // namespace vecto::ui::windows
