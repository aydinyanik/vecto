#include "histogram_view.hpp"
#include "ui_theme.hpp"

namespace vecto::ui::windows {

void paint_histogram(QPainter& painter, QRectF graph, const HistogramPresentation& view) {
  if (!view.snapshot.result || view.snapshot.status == application::HistogramStatus::unavailable) return;
  const auto& bins = view.snapshot.result->bins;
  const auto domain = view.snapshot.result->request.domain;
  const bool derived = domain == application::HistogramDomain::luminosity || domain == application::HistogramDomain::saturation;
  const auto color=view.snapshot.result->color;
  const bool component=view.color_component && *view.color_component<3 && color;
  const auto row=[&](unsigned channel) -> const std::array<double,256>& {
    return component?color->distribution[*view.color_component]:bins[channel];
  };
  const auto height = [&](double value) { return view.logarithmic ? std::log1p(value) : value; };
  const auto visible = [&](unsigned channel) {
    if (derived) return channel == 0;
    if (component) return channel==0;
    return view.channels == HistogramChannels::rgb || !view.selected
        ? channel < 3 : view.selected == channel+1;
  };
  double peak{};
  for (unsigned c = 0; c < bins.size(); ++c) if (visible(c))
    for (double value : row(c)) peak = std::max(peak, height(value));
  if (peak <= 0) return;
  painter.save(); painter.setClipRect(graph);
  const std::array<QColor, 4> colors{QColor("#FF6868"), QColor("#68DB86"), QColor("#709FFF"), QColor("#C9A7EB")};
  for (unsigned c = 0; c < bins.size(); ++c) if (visible(c)) {
    QPainterPath path; path.moveTo(graph.bottomLeft());
    for (unsigned b = 0; b < 256; ++b) {
      const unsigned index=component && *view.color_component==0?(b+unsigned(view.rotation*256))%256:b;
      const double y = graph.bottom() - .88*graph.height()*height(row(c)[index])/peak;
      path.lineTo(graph.left()+graph.width()*b/256, y);
      path.lineTo(graph.left()+graph.width()*(b+1)/256, y);
    }
    path.lineTo(graph.bottomRight()); path.closeSubpath();
    auto color = derived ? product_palette().color(QPalette::Highlight) : colors[c];
    color.setAlpha(view.snapshot.status == application::HistogramStatus::stale ? 25 : 43);
    painter.fillPath(path, color);
    color.setAlpha(80); painter.setPen(QPen(color, .65)); painter.drawPath(path);
  }
  if (view.snapshot.result->analysis_range) {
    painter.setPen(QPen(product_palette().color(QPalette::Text),1,Qt::DashLine));
    for (double endpoint : *view.snapshot.result->analysis_range) {
      const double x = graph.left() + std::clamp(endpoint,0.,1.)*graph.width();
      painter.drawLine(QPointF(x,graph.top()),QPointF(x,graph.bottom()));
    }
  }
  painter.restore();
}

HistogramView::HistogramView(QWidget* parent)
  : QWidget(parent) {
  setAccessibleName(QStringLiteral("Input histogram")); setMinimumSize(160, 100);
  setFocusPolicy(Qt::NoFocus);
}

void HistogramView::setPresentation(HistogramPresentation presentation) { view_ = std::move(presentation); update(); }

void HistogramView::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.fillRect(rect(), product_palette().color(QPalette::Base));
  paint_histogram(painter, QRectF(rect()).adjusted(4, 4, -4, -4), view_);
}

}  // namespace vecto::ui::windows
