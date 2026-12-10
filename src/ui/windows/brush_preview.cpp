#include "brush_preview.hpp"
#include "ui_icons.hpp"
#include "vecto/core/brush_grain.hpp"

#include <QtGui/QImage>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace vecto::ui::windows {

core::CanonicalPath brush_sample_path() {
  core::CanonicalPath path;
  path.elements = {{core::PathVerb::move, {{{18,62}}}},
      {core::PathVerb::cubic, {{{65,74},{51,8},{104,25}}}},
      {core::PathVerb::cubic, {{{150,42},{146,80},{204,25}}}}};
  path.bounds = {18,8,186,72};
  return path;
}

core::EvaluatedAppearanceEntry preview_brush_entry(const core::AppearanceEntry& source) {
  auto entry = core::evaluate_appearance_entry(source);
  entry.source_pressure_profile = {{0,0.2},{0.25,0.8},{0.5,1},{0.8,0.7},{1,0.2}};
  if (source.brush_tilt_shading > 0)
    entry.source_pressure_profile = {{0,.2,0,.15},{.25,.8,0,.8},{.5,1,0,.95},{.8,.7,0,.8},{1,.2,0,.15}};
  return entry;
}

QImage masked_brush_preview(QImage image, const geometry::BrushCoverage& coverage, const QTransform& local_to_device) {
  if (!coverage.texture) return image;
  bool invertible = false;
  const auto to_local = local_to_device.inverted(&invertible);
  if (!invertible) return image;
  const qreal dpr = image.devicePixelRatio();
  image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  const bool buildup = core::brush_grain_builds_up(coverage.texture->layers);
  for (int y = 0; y < image.height(); ++y) {
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < image.width(); ++x) {
      if (!qAlpha(row[x])) continue;
      const auto local = to_local.map(QPointF(x + .5, y + .5));
      double alpha = geometry::brush_texture_alpha(*coverage.texture, {local.x(), local.y()});
      // Dry stroke grain is contact, which the pixel's coverage fills.
      if (buildup) {
        const double covered = qAlpha(row[x]) / 255.0;
        alpha = core::brush_grain_buildup(covered, alpha) / covered;
      }
      const auto scale = [alpha](int channel) { return int(std::lround(channel * alpha)); };
      row[x] = qRgba(scale(qRed(row[x])), scale(qGreen(row[x])), scale(qBlue(row[x])), scale(qAlpha(row[x])));
    }
  }
  image.setDevicePixelRatio(dpr);
  return image;
}

namespace {
QPainterPath mark_outline(const geometry::BrushMark& mark) {
  QPainterPath outline; outline.setFillRule(mark.even_odd ? Qt::OddEvenFill : Qt::WindingFill);
  for (const auto& contour : mark.contours) {
    if (contour.empty()) continue;
    outline.moveTo(contour.front().x, contour.front().y);
    for (std::size_t i = 1; i < contour.size(); ++i) outline.lineTo(contour[i].x, contour[i].y);
    outline.closeSubpath();
  }
  return outline;
}
// Marks samples x = left + k/2 + (.25 or .75) on the row at y that lie inside
// the outline. Same rule as QPolygonF::containsPoint (horizontal edges skipped,
// implicit close, crossings at or left of the sample count), but each edge is
// intersected once per row instead of once per sample.
void outline_row_coverage(const QPolygonF& outline, Qt::FillRule fill, double y, int left,
                          std::vector<std::uint8_t>& row, std::vector<std::pair<double, int>>& crossings) {
  if (outline.isEmpty()) return;
  crossings.clear();
  const auto edge = [&](const QPointF& from, const QPointF& to) {
    double x1 = from.x(), y1 = from.y(), x2 = to.x(), y2 = to.y();
    int direction = 1;
    if (qFuzzyCompare(y1, y2)) return;
    if (y2 < y1) { std::swap(x1, x2); std::swap(y1, y2); direction = -1; }
    if (y >= y1 && y < y2) crossings.emplace_back(x1 + ((x2 - x1) / (y2 - y1)) * (y - y1), direction);
  };
  for (qsizetype i = 1; i < outline.size(); ++i) edge(outline[i - 1], outline[i]);
  if (outline.back() != outline.front()) edge(outline.back(), outline.front());
  if (crossings.empty()) return;
  std::ranges::sort(crossings, {}, &std::pair<double, int>::first);
  int winding = 0;
  std::size_t next = 0;
  for (std::size_t k = 0; k < row.size(); ++k) {
    const double x = double(left + int(k / 2)) + (k % 2 ? .75 : .25);
    while (next < crossings.size() && crossings[next].first <= x) winding += crossings[next++].second;
    if (fill == Qt::WindingFill ? winding != 0 : winding % 2 != 0) row[k] = 1;
  }
}

// Image-tip marks are splatted in software against the pre-scaled tip: hundreds
// of small transformed QPainter image draws cost far more than sampling the tip
// per covered device pixel. Build Up composites over; Glaze keeps the maximum.
// Dual Brush pieces are clipped with 2x2 coverage samples.
void splat_image_marks(QPainter& painter, const geometry::BrushCoverage& coverage, const QImage& tip, double base_opacity,
                       const std::function<QColor(const geometry::BrushMark&)>& color_of) {
  const QTransform device = painter.deviceTransform();
  const qreal dpr = painter.device()->devicePixelRatio();
  const int width = int(painter.device()->width() * dpr), height = int(painter.device()->height() * dpr);
  const bool glaze = coverage.rendering != core::BrushRendering::build_up;
  const bool image_tip = !coverage.tip_image.pixels.empty();
  std::vector<std::array<float, 4>> buffer(std::size_t(width) * std::size_t(height));
  const int tw = tip.width(), th = tip.height();
  const uchar* bits = tip.constBits();
  const qsizetype stride = tip.bytesPerLine();
  const auto texel = [&](int x, int y) {
    return x < 0 || y < 0 || x >= tw || y >= th ? 0.F : float(bits[y * stride + x]) * (1.F / 255.F);
  };
  // Tips keep a black margin; only their painted texels need visiting.
  int left = tw, top = th, right = -1, bottom = -1;
  for (int y = 0; y < th; ++y)
    for (int x = 0; x < tw; ++x)
      if (bits[y * stride + x]) { left = std::min(left, x); right = std::max(right, x); top = std::min(top, y); bottom = std::max(bottom, y); }
  if (right < 0) return;
  const QRectF content(double(left - 1) / tw, double(top - 1) / th, double(right - left + 3) / tw, double(bottom - top + 3) / th);
  QColor ink;
  // Dual Brush piece coverage per pixel: 2x2 samples, counted once per scanline.
  std::vector<std::uint8_t> inside, sample_row;
  std::vector<std::pair<double, int>> crossings;
  for (const auto& mark : coverage.marks) {
    const auto& f = *mark.tip_frame;
    const QTransform to_device = QTransform(f.a, f.b, f.c, f.d, f.tx, f.ty) * device;
    bool invertible = false;
    const QTransform to_uv = to_device.inverted(&invertible);
    if (!invertible) continue;
    QRect box = to_device.mapRect(content).toAlignedRect().adjusted(-1, -1, 1, 1) & QRect(0, 0, width, height);
    const QColor color = color_of(mark);
    if (!ink.isValid()) ink = color;
    const float alpha = float(color.alphaF() * mark.opacity * base_opacity);
    const bool piece = !image_tip || mark.contours.size() != 1 || mark.contours.front().size() != 4;
    const auto origin = coverage.tip_texture ? geometry::brush_tip_texture_origin(*coverage.tip_texture, mark.tip_texture_index) : core::Point{};
    std::vector<QPolygonF> outlines;
    if (piece) {
      QRectF bounds;
      for (const auto& contour : mark.contours) {
        QPolygonF polygon;
        for (const auto& point : contour) polygon << device.map(QPointF(point.x, point.y));
        bounds |= polygon.boundingRect();
        outlines.push_back(std::move(polygon));
      }
      box = (image_tip ? box & bounds.toAlignedRect() : bounds.toAlignedRect()) & QRect(0, 0, width, height);
    }
    if (box.isEmpty()) continue;

    const auto fill = mark.even_odd ? Qt::OddEvenFill : Qt::WindingFill;
    const int samples = 2 * box.width();
    if (piece) inside.assign(std::size_t(box.width()), 0);
    for (int y = box.top(); y <= box.bottom(); ++y) {
      if (piece) {
        std::ranges::fill(inside, std::uint8_t{});
        for (const double dy : {.25, .75}) {
          sample_row.assign(std::size_t(samples), 0);
          for (const auto& outline : outlines) outline_row_coverage(outline, fill, y + dy, box.left(), sample_row, crossings);
          for (int k = 0; k < samples; ++k) inside[std::size_t(k / 2)] += sample_row[std::size_t(k)];
        }
      }
      for (int x = box.left(); x <= box.right(); ++x) {
        float share = 1;
        if (piece) {
          const int covered = inside[std::size_t(x - box.left())];
          if (!covered) continue;
          share = covered * .25F;
        }
        const double fx = ((x + .5) * to_uv.m11() + (y + .5) * to_uv.m21() + to_uv.dx()) * tw - .5;
        const double fy = ((x + .5) * to_uv.m12() + (y + .5) * to_uv.m22() + to_uv.dy()) * th - .5;
        if (image_tip && (fx <= -1 || fy <= -1 || fx >= tw || fy >= th)) continue;
        const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
        const float u = float(fx - ix), v = float(fy - iy);
        const float top = texel(ix, iy) + (texel(ix + 1, iy) - texel(ix, iy)) * u;
        const float bottom = texel(ix, iy + 1) + (texel(ix + 1, iy + 1) - texel(ix, iy + 1)) * u;
        const float grain = coverage.tip_texture ? float(geometry::brush_texture_alpha(*coverage.tip_texture,
            {origin.x+(fx+.5)/tw, origin.y+(fy+.5)/th})) : 1.F;
        const float a = (image_tip ? top + (bottom - top) * v : 1.F) * alpha * share * grain;
        if (a <= 0) continue;
        auto& out = buffer[std::size_t(y) * std::size_t(width) + std::size_t(x)];
        if (glaze) { out[3] = std::max(out[3], a); continue; }
        const float keep = 1 - a;
        out = {float(color.redF()) * a + out[0] * keep, float(color.greenF()) * a + out[1] * keep,
               float(color.blueF()) * a + out[2] * keep, a + out[3] * keep};
      }
    }
  }
  if (!ink.isValid()) return;
  QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
  for (int y = 0; y < height; ++y) {
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < width; ++x) {
      auto px = buffer[std::size_t(y) * std::size_t(width) + std::size_t(x)];
      if (glaze) px = {float(ink.redF()) * px[3], float(ink.greenF()) * px[3], float(ink.blueF()) * px[3], px[3]};
      const auto byte = [](float value) { return std::clamp(int(std::lround(value * 255)), 0, 255); };
      row[x] = qRgba(byte(px[0]), byte(px[1]), byte(px[2]), byte(px[3]));
    }
  }
  painter.save(); painter.resetTransform(); painter.setOpacity(1);
  painter.drawImage(QRectF(0, 0, width / dpr, height / dpr), image);
  painter.restore();
}
}  // namespace

void paint_brush_marks(QPainter& painter, const geometry::BrushCoverage& coverage, double base_opacity, int tip_size,
                       const std::function<QColor(const geometry::BrushMark&)>& color_of) {
  if (const auto& image = coverage.tip_image; !image.pixels.empty() &&
      std::ranges::all_of(coverage.marks, [](const auto& mark) { return mark.tip_frame.has_value(); })) {
    // Resample the tip once, near the largest stamp's device size.
    const double device_scale = std::sqrt(std::abs(painter.deviceTransform().determinant()));
    double extent = 8;
    for (const auto& mark : coverage.marks)
      extent = std::max({extent, std::hypot(mark.tip_frame->a, mark.tip_frame->b) * device_scale,
                         std::hypot(mark.tip_frame->c, mark.tip_frame->d) * device_scale});
    const int side = std::min(tip_size, int(std::ceil(extent * 1.25)));
    const auto tip = QImage(image.pixels.data(), int(image.width), int(image.height), int(image.width), QImage::Format_Grayscale8)
        .scaled(std::min(side, int(image.width)), std::min(side, int(image.height)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    splat_image_marks(painter, coverage, tip, base_opacity, color_of);
    return;
  }
  if (coverage.tip_texture && std::ranges::all_of(coverage.marks, [](const auto& mark) { return mark.tip_frame.has_value(); })) {
    QImage solid(1, 1, QImage::Format_Grayscale8); solid.fill(255);
    splat_image_marks(painter, coverage, solid, base_opacity, color_of);
    return;
  }
  if (coverage.rendering != core::BrushRendering::build_up) {
    // Glaze keeps each pixel's strongest mark: Lighten over an opaque black layer
    // is a per-pixel maximum of grey coverage, tinted with one color afterwards.
    const qreal dpr = painter.device()->devicePixelRatio();
    const QSize device(int(painter.device()->width() * dpr), int(painter.device()->height() * dpr));
    QImage layer(device, QImage::Format_RGB32); layer.fill(Qt::black);
    QPainter max(&layer); max.setRenderHint(QPainter::Antialiasing);
    max.setCompositionMode(QPainter::CompositionMode_Lighten); max.setPen(Qt::NoPen);
    max.setTransform(painter.deviceTransform());
    QColor ink;
    for (const auto& mark : coverage.marks) {
      if (!ink.isValid()) ink = color_of(mark);
      const int level = std::clamp(int(std::lround(mark.opacity * base_opacity * 255)), 0, 255);
      max.setBrush(QColor(level, level, level)); max.drawPath(mark_outline(mark));
    }
    max.end();
    if (!ink.isValid()) return;
    QImage tinted(device, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < device.height(); ++y) {
      const auto* source = reinterpret_cast<const QRgb*>(layer.constScanLine(y));
      auto* row = reinterpret_cast<QRgb*>(tinted.scanLine(y));
      for (int x = 0; x < device.width(); ++x) {
        const int a = qRed(source[x]) * ink.alpha() / 255;
        row[x] = qRgba(ink.red() * a / 255, ink.green() * a / 255, ink.blue() * a / 255, a);
      }
    }
    painter.save(); painter.resetTransform();
    painter.drawImage(QRectF(QPointF(0, 0), QSizeF(device) / dpr), tinted);
    painter.restore();
    return;
  }
  for (const auto& mark : coverage.marks) {
    painter.setOpacity(mark.opacity * base_opacity);
    painter.setBrush(color_of(mark)); painter.drawPath(mark_outline(mark));
  }
  painter.setOpacity(1);
}

QPixmap brush_thumbnail(const core::AppearanceEntry& brush, QSize size, qreal dpr, bool stroke_color, bool handwriting) {
  return QPixmap::fromImage(brush_thumbnail_image(brush, size, dpr, stroke_color, handwriting));
}

QImage brush_thumbnail_image(const core::AppearanceEntry& brush, QSize size, qreal dpr, bool stroke_color, bool handwriting) {
  QImage pixmap(size * dpr, QImage::Format_ARGB32_Premultiplied); pixmap.setDevicePixelRatio(dpr); pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap); painter.setRenderHint(QPainter::Antialiasing);
  auto path = brush_sample_path();
  const bool wide = size.width() > size.height() * 3;
  double writing_scale=1;
  if(handwriting) {
    path=brush_handwriting_path();
    writing_scale=std::max(.01,std::min((size.width()-48.)/400.,(size.height()-32.)/100.));
    const core::Point offset{(size.width()-400*writing_scale)/2.,(size.height()-100*writing_scale)/2.};
    for(auto& element:path.elements)for(auto& point:element.points)
      point={offset.x+point.x*writing_scale,offset.y+point.y*writing_scale};
    path.bounds={offset.x,offset.y,400*writing_scale,100*writing_scale};
  } else if (wide) {
    const double w = size.width(), h = size.height();
    path.elements = {{core::PathVerb::move, {{{w*.08,h*.59}}}},
        {core::PathVerb::cubic, {{{w*.35,h*-.05},{w*.58,h*1.15},{w*.92,h*.38}}}}};
    path.bounds = {w*.08, 0, w*.84, h};
  }
  auto entry = preview_brush_entry(brush);
  // Library thumbnails show every brush in one light ink on the dark panel, so
  // artwork that follows the Stroke colour is not tinted by the preset's own ink.
  constexpr core::Color preview_ink{235, 237, 236, 255};
  if (!stroke_color) entry.color = preview_ink;
  entry.stroke_width = handwriting ? std::clamp(entry.stroke_width*.45*writing_scale,1.,36.) : std::clamp(entry.stroke_width, 2.0, 38.0);
  if (entry.brush_family == core::BrushFamily::none) entry.brush_family = core::BrushFamily::basic;
  const auto table = geometry::build_arc_length_table(path, core::EvaluationQuality::preview);
  const auto coverage = geometry::evaluate_brush(entry, path, table, {});
  const double scale = wide || handwriting ? 1 : std::min(size.width() / 224.0, size.height() / 96.0);
  if (!wide && !handwriting) painter.translate((size.width() - 224 * scale) / 2, (size.height() - 96 * scale) / 2);
  painter.scale(scale, scale); painter.setPen(Qt::NoPen);
  const auto& opacity=brush.brush_behavior.get().mappings[core::kBrushOpacityChannel];
  const double base_opacity = !opacity.active() ? brush.opacity : 1;
  paint_brush_marks(painter, coverage, base_opacity, 128, [&](const geometry::BrushMark& mark) {
    if (!mark.color && !stroke_color) return QColor(235,237,236);
    const auto rgb = core::color_in_space(mark.color.value_or(entry.color), core::ColorSpace::srgb);
    return QColor(core::sdr_byte(rgb.red), core::sdr_byte(rgb.green), core::sdr_byte(rgb.blue), core::sdr_byte(rgb.alpha));
  });
  const auto device = painter.deviceTransform();
  painter.end();
  return masked_brush_preview(std::move(pixmap), coverage, device);
}

QIcon brush_fitting_icon(core::BrushFitting fitting) {
  QPixmap image(200,28); image.fill(Qt::transparent);
  QPainter painter(&image); painter.setRenderHint(QPainter::Antialiasing);
  const double left=fitting==core::BrushFitting::proportional ? 35:12;
  const double right=200-left;
  QPainterPath shape;shape.moveTo(left,17);shape.cubicTo(70,-4,112,24,right,11);
  shape.cubicTo(126,34,78,8,left,17);shape.closeSubpath();
  painter.fillPath(shape,QColor(225,225,220));
  painter.setPen(QPen(fitting==core::BrushFitting::guides ? QColor(217,149,80):QColor(128,130,122),1,Qt::DashLine));
  for(const double x:{fitting==core::BrushFitting::guides ? 40:left,fitting==core::BrushFitting::guides ? 160:right})painter.drawLine(QPointF(x,2),QPointF(x,26));
  return QIcon(image);
}

BrushPreview::BrushPreview(QWidget* parent)
  : QWidget(parent) {
  setMinimumHeight(84); setObjectName(QStringLiteral("BrushSamplePreview"));
  setAccessibleName(QStringLiteral("Brush sample stroke preview"));
  setMouseTracking(true);
}

void BrushPreview::setBrush(const core::AppearanceEntry& entry) {
  if (entry_ && *entry_ == entry) return;
  entry_ = entry; cached_ = {}; update();
}

void BrushPreview::setGuidesVisible(bool visible) { guides_ = visible; update(); }

void BrushPreview::setStrokeColorVisible(bool visible) { if(stroke_color_!=visible){stroke_color_=visible;cached_={};update();} }

int BrushPreview::selectedGuide() const {return selected_guide_;}

void BrushPreview::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
  p.setPen(theme_color(QColor("#3A3A3A"))); p.setBrush(theme_color(QColor("#141513")));
  const qreal radius = ui_corner_radius(5, this);
  p.drawRoundedRect(rect().adjusted(0,0,-1,-1), radius, radius);
  if (!entry_) return;
  if (cached_.isNull() || cached_.deviceIndependentSize() != QSizeF(size())) {
    cached_ = brush_thumbnail(*entry_, size(), devicePixelRatioF(),stroke_color_);
    cached_icon_ = stroke_color_ ? QIcon{} : ui_preview_icon(cached_);
  }
  if (stroke_color_) p.drawPixmap(0,0,cached_);
  else cached_icon_.paint(&p,rect());
  if (guides_ && entry_->brush_fitting == core::BrushFitting::guides) {
    p.setPen(QPen(theme_color(QColor("#dd954e")),1.5,Qt::DashLine)); p.setBrush(theme_color(QColor("#dd954e")));
    for (double guide : {entry_->brush_guide_start, entry_->brush_guide_end}) {
      const double x = width() * (.08 + .84 * guide);
      p.drawLine(QPointF(x,6),QPointF(x,height()-20)); p.drawEllipse(QPointF(x,height()*.5),5,5);
    }
    p.setPen(theme_color(QColor("#dd954e"))); p.drawText(rect().adjusted(0,0,0,-3),Qt::AlignHCenter|Qt::AlignBottom,QStringLiteral("Stretch region"));
  }
}

void BrushPreview::mousePressEvent(QMouseEvent* event) {
  if (!guides_ || !entry_ || entry_->brush_fitting != core::BrushFitting::guides ||
      event->button() != Qt::LeftButton || event->modifiers().testFlag(Qt::AltModifier)) return;
  const double u = (event->position().x() / width() - .08) / .84;
  guide_drag_ = std::abs(u-entry_->brush_guide_start) < std::abs(u-entry_->brush_guide_end) ? 0 : 1;
  if(selected_guide_!=guide_drag_) {selected_guide_=guide_drag_;if(selectionChanged)selectionChanged();}
  setFocus(); editGuide(event->position().x());
}

void BrushPreview::mouseMoveEvent(QMouseEvent* event) {
  if (guide_drag_ >= 0) editGuide(event->position().x());
  else if(guides_ && entry_) {
    const double u=(event->position().x()/width()-.08)/.84;
    const int index=std::abs(u-entry_->brush_guide_start)<std::abs(u-entry_->brush_guide_end) ? 0:1;
    if(index!=selected_guide_){selected_guide_=index;if(selectionChanged)selectionChanged();}
  }
}

void BrushPreview::mouseReleaseEvent(QMouseEvent*) { if (std::exchange(guide_drag_,-1) >= 0 && finished) finished(); }

void BrushPreview::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && guide_drag_ >= 0) { guide_drag_=-1; if(canceled)canceled(); event->accept(); }
  else if(guides_ && entry_ && (event->key()==Qt::Key_Left || event->key()==Qt::Key_Right)) {
    selected_guide_=event->key()==Qt::Key_Left ? 0:1;if(selectionChanged)selectionChanged();event->accept();
  } else if(guides_ && entry_ && (event->key()==Qt::Key_Up || event->key()==Qt::Key_Down)) {
    const double value=selected_guide_ ? entry_->brush_guide_end:entry_->brush_guide_start;
    if(guidesEdited)guidesEdited(selected_guide_,std::clamp(value+(event->key()==Qt::Key_Up ? .01:-.01),0.,1.));
    if(finished)finished();event->accept();
  }
  else QWidget::keyPressEvent(event);
}

void BrushPreview::editGuide(double x) { if (guidesEdited) guidesEdited(guide_drag_,std::clamp((x/width()-.08)/.84,0.,1.)); }

}  // namespace vecto::ui::windows
