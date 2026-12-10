#include "kaleidoscope_pattern_preview.hpp"

namespace vecto::ui::windows {

QIcon kaleidoscope_pattern_preview(core::KaleidoscopePattern pattern) {
  QPixmap image(96, 64); image.setDevicePixelRatio(2); image.fill(QColor(35,35,35));
  QPainter painter(&image); painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor(212,134,67), .8));
  painter.translate(24,16);
  constexpr double pi = std::numbers::pi;
  const auto point = [](double r, double a) { return QPointF(r*std::cos(a),r*std::sin(a)); };
  using P = core::KaleidoscopePattern;
  if (pattern == P::square_grid || pattern == P::diamond_grid) {
    if (pattern == P::diamond_grid) painter.rotate(45);
    for (int y=-3;y<3;++y) for (int x=-3;x<3;++x) {
      const double px=x*10., py=y*10.;
      painter.drawRect(QRectF(px,py,10,10));
      QPolygonF corner;
      corner << QPointF(px+(x%2 ? 10:0),py+(y%2 ? 10:0)) << QPointF(px+5,py+5)
             << QPointF(px+(x%2 ? 10:0),py+5);
      painter.setBrush(QColor(150,150,150)); painter.drawPolygon(corner); painter.setBrush(Qt::NoBrush);
    }
  } else if (pattern == P::triangle_grid || pattern == P::hexagon_grid) {
    const double radius=pattern==P::triangle_grid ? 12 : 9;
    for (int x=-2;x<=2;++x) for (int y=-2;y<=2;++y) {
      const QPointF center(1.5*radius*x,std::sqrt(3.)*radius*(y+x*.5));
      QPolygonF hex;
      for (int i=0;i<6;++i) hex << center+point(radius,i*pi/3);
      painter.drawPolygon(hex);
      const int count=pattern==P::triangle_grid ? 6 : 12;
      for (int i=0;i<count;++i) painter.drawLine(center,center+point(radius*(i%2 && count==12 ? .866 : 1),i*2*pi/count));
    }
  } else if (pattern == P::pinwheel) {
    for (int x=-1;x<=1;++x) for (int y=-1;y<=1;++y) {
      painter.save(); painter.translate(x*20,y*20);
      for (int i=0;i<4;++i) {
        QPolygonF arm; arm << QPointF(0,0) << QPointF(10,0) << QPointF(10,7);
        painter.setBrush(i%2 ? QColor(150,150,150) : QColor(85,85,85));
        painter.drawPolygon(arm); painter.rotate(90);
      }
      painter.restore();
    }
  } else {
    if (pattern==P::concentric) for (int i=1;i<=4;++i) painter.drawEllipse(QPointF{},i*6.,i*6.);
    if (pattern==P::starburst) {
      QPolygonF star;
      for (int i=0;i<12;++i) star << point(i%2 ? 7:15,i*pi/6);
      painter.drawPolygon(star);
    }
    for (int i=0;i<6;++i) {
      QPainterPath line; line.moveTo(0,0);
      for (int r=1;r<=30;++r) {
        double a=i*pi/3;
        if (pattern==P::curved_radial) a-=.65*std::sin(pi*r/18);
        if (pattern==P::spiral) a+=r*.12;
        line.lineTo(point(r,a));
      }
      painter.drawPath(line);
    }
  }
  painter.end(); return QIcon(image);
}

}  // namespace vecto::ui::windows
