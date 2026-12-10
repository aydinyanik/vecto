// The error curves of a camera solve (TRACK-004 T4c; spec 11.5).
#include "camera_solve_error_plot.hpp"
#include "timeline_playhead_widgets.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme_colors.hpp"
#include "../../renderer/canvas_background_palette.hpp"
#include "vecto/core/solve_point_cloud.hpp"
#include <QtGui/QContextMenuEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>

namespace vecto::ui::windows {
namespace {
constexpr double kLeft = 44, kRight = 10, kTop = 38, kBottom = 20, kGap = 56, kDot = 2.6;
QColor qcolor(core::Color c) { return QColor::fromRgbF(float(c.red), float(c.green), float(c.blue), float(c.alpha)); }
// A readable grid step for an axis reaching `top` px of error.
double grid_step(double top) {
  for (const double step : {.1, .25, .5, 1., 2., 5., 10., 25., 50., 100.}) if (top / step <= 5) return step;
  return 250;
}
QString px(double value) { return QString::number(value, 'f', value < 10 ? 2 : 1) + QStringLiteral(" px"); }
} // namespace

CameraSolveErrorPlot::CameraSolveErrorPlot(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("tracking.solve-errors.plot"));
  setMouseTracking(true);
  setFocusPolicy(Qt::ClickFocus);
  setAccessibleName(QStringLiteral("Solve error curves"));
}

void CameraSolveErrorPlot::set_data(Data data) {
  data_ = std::move(data);
  rescale();
  update();
}

std::vector<const core::SolvedTrack*> CameraSolveErrorPlot::drawn_tracks() const {
  std::vector<const core::SolvedTrack*> tracks;
  if (!data_.errors) return tracks;
  for (const auto id : data_.tracks) {
    if (tracks.size() >= kSolveErrorPlotTracks) break;
    if (const auto* track = core::solve_errors_track(*data_.errors, id); track && !track->observations.empty()) tracks.push_back(track);
  }
  return tracks;
}

void CameraSolveErrorPlot::rescale() {
  if (!data_.errors) { frame_top_ = track_top_ = 1; return; }
  const double high = data_.errors->high;
  // The frame RMS decides the scale (its spikes are what the curve is for); the worst observations above it are clipped.
  frame_top_ = std::max(high * 1.3, double(data_.errors->peak_rms) * 1.2);
  double worst{};
  for (const auto* track : drawn_tracks()) for (const auto& o : track->observations) worst = std::max(worst, double(o.error));
  track_top_ = std::max(high * 1.6, std::min(worst * 1.08, high * 8));
}

QRectF CameraSolveErrorPlot::frame_rect() const {
  const double bottom = drawn_tracks().empty() ? height() - kBottom : kTop + (height() - kTop - kBottom - kGap) * .58;
  return QRectF(QPointF(kLeft, kTop), QPointF(width() - kRight, bottom));
}
QRectF CameraSolveErrorPlot::track_rect() const {
  if (drawn_tracks().empty()) return {};
  const auto frame = frame_rect();
  return QRectF(QPointF(kLeft, frame.bottom() + kGap), QPointF(width() - kRight, height() - kBottom));
}
double CameraSolveErrorPlot::slot_x(double slot) const {
  const auto rect = frame_rect();
  const auto n = data_.errors ? data_.errors->range_frames : 0;
  if (n <= 1) return rect.center().x();
  return rect.left() + rect.width() * slot / double(n - 1);
}
double CameraSolveErrorPlot::camera_x(std::size_t camera) const {
  if (!data_.errors || camera >= data_.errors->frames.size()) return frame_rect().center().x();
  return slot_x(data_.errors->frames[camera].slot);
}
double CameraSolveErrorPlot::frame_y(double error) const {
  const auto rect = frame_rect();
  return rect.bottom() - rect.height() * std::clamp(error / frame_top_, 0., 1.);
}
double CameraSolveErrorPlot::track_y(double error) const {
  const auto rect = track_rect();
  return rect.bottom() - rect.height() * std::clamp(error / track_top_, 0., 1.);
}

std::optional<CameraSolveErrorPlot::Hit> CameraSolveErrorPlot::hit(QPointF at) const {
  if (!data_.errors || data_.errors->frames.empty()) return std::nullopt;
  const auto& frames = data_.errors->frames;
  const auto nearest_camera = [&] {
    // The solved frame whose slot is nearest the pointer (an unsolved frame has none of its own).
    const auto rect = frame_rect();
    const auto range = data_.errors->range_frames;
    const double t = range > 1 ? (at.x() - rect.left()) / rect.width() * double(range - 1) : 0;
    const auto next = std::ranges::lower_bound(frames, t, {}, [](const core::SolveFrameErrors& f) { return double(f.slot); });
    if (next == frames.begin()) return std::size_t{0};
    if (next == frames.end()) return frames.size() - 1;
    const auto before = std::prev(next);
    return std::size_t((t - double(before->slot) <= double(next->slot) - t ? before : next) - frames.begin());
  };
  const auto frame = frame_rect().adjusted(-6, -6, 6, 14);
  if (frame.contains(at)) return Hit{nearest_camera(), std::nullopt};
  const auto tracks = track_rect().adjusted(-6, -6, 6, 6);
  if (!tracks.contains(at)) return std::nullopt;
  // The nearest drawn point of a track (within 8 px), else the frame alone.
  double best = 8 * 8;
  std::optional<Hit> nearest;
  for (const auto* track : drawn_tracks())
    for (const auto& o : track->observations) {
      const double dx = camera_x(o.camera) - at.x(), dy = track_y(o.error) - at.y();
      if (const double d = dx * dx + dy * dy; d <= best) { best = d; nearest = Hit{o.camera, track->track}; }
    }
  // Missing every point selects nothing (a near miss never replaces the selection).
  return nearest;
}

void CameraSolveErrorPlot::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const auto palette = canvas_theme_palette();
  const QColor well = theme_color(QColor(0x1d, 0x1d, 0x1d)), grid = theme_color(QColor(0x34, 0x34, 0x34)),
               text = theme_color(QColor(0xc8, 0xc8, 0xc8)), neutral = theme_color(QColor(0x8c, 0x8c, 0x8c));
  const QColor outline = qcolor(palette.tracking_backing), marker = qcolor(palette.tracking_point);
  const std::array<QColor, 3> bands{qcolor(palette.solve_good), qcolor(palette.solve_warning), qcolor(palette.solve_high)};
  const auto frame = frame_rect();
  p.fillRect(frame, well);
  p.setFont(font());
  if (!data_.errors || data_.errors->frames.empty()) {
    p.setPen(text);
    p.drawText(frame, Qt::AlignCenter | Qt::TextWordWrap, QStringLiteral("No camera solve: run Camera Track or Solve first."));
    return;
  }
  const auto& errors = *data_.errors;
  const auto n = errors.frames.size();
  const double high = errors.high, warning = errors.warning;
  const auto band = [&](double e) { return bands[std::size_t(core::solve_point_cloud_band(float(e), warning, high))]; };
  // The y axis grid and labels.
  const auto axis = [&](const QRectF& rect, double top, const auto& y_of, const QString& title) {
    const double step = grid_step(top);
    p.setPen(QPen(grid, 1));
    for (double v = step; v <= top + 1e-9; v += step) p.drawLine(QPointF(rect.left(), y_of(v)), QPointF(rect.right(), y_of(v)));
    p.setPen(text);
    for (double v = 0; v <= top + 1e-9; v += step)
      p.drawText(QRectF(0, y_of(v) - 8, kLeft - 6, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'g', 3));
    p.drawText(QRectF(rect.left() - kLeft + 4, rect.top() - kTop + 1, rect.width() + kLeft - 4, 16), Qt::AlignLeft | Qt::AlignVCenter, title);
  };
  axis(frame, frame_top_, [&](double v) { return frame_y(v); },
       QStringLiteral("Per solved frame: RMS (dots, coloured by error) and worst inlier (faint), px; unsolved frames leave gaps"));
  // The high-error threshold, the same as the Tracks list's High solve error and the point cloud's pink.
  const auto threshold = [&](const QRectF& rect, double y) {
    QPen pen(bands[2], 1.25, Qt::DashLine); p.setPen(pen);
    p.drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
    p.setPen(text);
    p.drawText(QRectF(rect.left(), y - 15, rect.width() - 4, 14), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("High ") + px(high));
  };
  // RMS area under the worst inlier's faint line (clipped at the top), then the RMS line and its dots; an unsolved
  // frame (no camera passed the registration gate there) breaks them: a gap, never a good-looking dip.
  QPainterPath area, worst_line, rms_line;
  for (std::size_t c = 0; c < n; ++c) {
    const bool start = c == 0 || errors.frames[c].slot != errors.frames[c - 1].slot + 1;
    const bool end = c + 1 == n || errors.frames[c + 1].slot != errors.frames[c].slot + 1;
    const double x = camera_x(c);
    const QPointF worst(x, frame_y(errors.frames[c].worst)), rms(x, frame_y(errors.frames[c].rms));
    if (start) { area.moveTo(x, frame.bottom()); worst_line.moveTo(worst); rms_line.moveTo(rms); }
    else { worst_line.lineTo(worst); rms_line.lineTo(rms); }
    area.lineTo(rms);
    if (end) { area.lineTo(x, frame.bottom()); area.closeSubpath(); }
  }
  QColor fill = neutral; fill.setAlpha(70);
  p.fillPath(area, fill);
  QColor faint = neutral; faint.setAlpha(150);
  p.save(); p.setClipRect(frame.adjusted(0, -1, 0, 1));
  p.setPen(QPen(faint, 1)); p.setBrush(Qt::NoBrush); p.drawPath(worst_line);
  p.setPen(QPen(text, 1.2)); p.drawPath(rms_line);
  p.restore();
  // Unsolved stretches: a bar in the high band along the axis.
  if (errors.range_frames > n) {
    const double half = errors.range_frames > 1 ? .5 * frame.width() / double(errors.range_frames - 1) : 0;
    std::uint32_t slot = 0;
    const auto gap = [&](std::uint32_t from, std::uint32_t to) {  // unsolved slots [from, to)
      if (from < to) p.fillRect(QRectF(QPointF(std::max(frame.left(), slot_x(from) - half), frame.bottom() - 4),
                                       QPointF(std::min(frame.right(), slot_x(to - 1) + half), frame.bottom())), bands[2]);
    };
    for (std::size_t c = 0; c < n; ++c) { gap(slot, errors.frames[c].slot); slot = errors.frames[c].slot + 1; }
    gap(slot, errors.range_frames);
  }
  threshold(frame, frame_y(high));
  for (std::size_t c = 0; c < n; ++c) {
    const double e = errors.frames[c].rms;
    p.setPen(QPen(outline, 1.2));
    if (errors.frames[c].inliers < core::kCameraSolveFrameInliers) {
      // Below the registration gate (the solver never publishes one): a hollow high-band triangle, never a good dot.
      const double x = camera_x(c);
      p.setBrush(Qt::NoBrush); p.setPen(QPen(bands[2], 1.6));
      p.drawPolygon(QPolygonF{{x - 4, frame.bottom() - 2}, {x + 4, frame.bottom() - 2}, {x, frame.bottom() - 9}});
      continue;
    }
    p.setBrush(band(e));
    p.drawEllipse(QPointF(camera_x(c), frame_y(e)), kDot, kDot);
  }
  // Frames with observations disabled since the solve.
  if (data_.disabled) {
    p.setPen(QPen(marker, 2));
    for (std::size_t c = 0; c < n; ++c)
      if (!data_.disabled->on(c).empty()) p.drawLine(QPointF(camera_x(c), frame.bottom() + 2), QPointF(camera_x(c), frame.bottom() + 7));
  }
  // Frame numbers under the axis: first, last and a few between.
  p.setPen(text);
  const auto label = [&](std::size_t c) { return c < data_.frames.size() && data_.frames[c] >= 0 ? QString::number(data_.frames[c]) : QString(); };
  const std::size_t labels = std::clamp<std::size_t>(std::size_t(frame.width() / 90), 2, 8);
  for (std::size_t i = 0; i < labels && n > 1; ++i) {
    const auto c = i * (n - 1) / (labels - 1);
    p.drawText(QRectF(camera_x(c) - 30, frame.bottom() + 6, 60, 14), Qt::AlignCenter, label(c));
  }
  // Track curves.
  const auto tracks = drawn_tracks();
  const auto track_area = track_rect();
  if (!tracks.empty()) {
    p.fillRect(track_area, well);
    const auto name = [&](core::Uuid id) {
      const auto at = std::size_t(std::ranges::find(data_.tracks, id) - data_.tracks.begin());
      return at < data_.names.size() ? QString::fromStdString(data_.names[at]) : QStringLiteral("Track");
    };
    QString title = tracks.size() == 1 ? QStringLiteral("Track %1: observation error, px").arg(name(tracks.front()->track))
                                                               : QStringLiteral("%1 selected tracks: observation error, px").arg(tracks.size());
    if (data_.tracks.size() > tracks.size()) title += QStringLiteral(" (first %1 of %2)").arg(tracks.size()).arg(data_.tracks.size());
    axis(track_area, track_top_, [&](double v) { return track_y(v); }, title);
    threshold(track_area, track_y(high));
    for (const auto* track : tracks) {
      QPainterPath line;
      std::optional<std::uint32_t> previous;  // the previous point's slot (a gap breaks the line)
      for (const auto& o : track->observations) {
        const QPointF at(camera_x(o.camera), track_y(o.error));
        const auto slot = errors.frames[o.camera].slot;
        previous && *previous + 1 == slot ? line.lineTo(at) : line.moveTo(at);
        previous = slot;
      }
      p.setPen(QPen(faint, 1)); p.setBrush(Qt::NoBrush); p.drawPath(line);
    }
    for (const auto* track : tracks) {
      const auto record = std::uint32_t(track - errors.solve->tracks.data());
      for (std::uint32_t i = 0; i < track->observations.size(); ++i) {
        const auto& o = track->observations[i];
        const QPointF at(camera_x(o.camera), std::max(track_area.top(), track_y(o.error)));
        // Disabled since the solve: crossed out in the marker colour; edited since: a square in the marker colour.
        const auto entry = errors.entry(record, i);
        const bool off = data_.disabled && data_.disabled->contains(o.camera, entry);
        if (data_.edited && data_.edited->contains(o.camera, entry)) {
          p.setBrush(Qt::NoBrush); p.setPen(QPen(marker, 1.2)); p.drawRect(QRectF(at - QPointF(4.5, 4.5), QSizeF(9, 9)));
        }
        if (off) {
          p.setPen(QPen(outline, 3.2)); p.drawLine(at + QPointF(-3, -3), at + QPointF(3, 3)); p.drawLine(at + QPointF(-3, 3), at + QPointF(3, -3));
          p.setPen(QPen(marker, 1.6)); p.drawLine(at + QPointF(-3, -3), at + QPointF(3, 3)); p.drawLine(at + QPointF(-3, 3), at + QPointF(3, -3));
          continue;
        }
        p.setPen(QPen(outline, 1.2));
        if (o.inlier) { p.setBrush(band(o.error)); p.drawEllipse(at, kDot, kDot); }
        else { p.setBrush(Qt::NoBrush); p.setPen(QPen(band(o.error), 1.4)); p.drawEllipse(at, kDot + .6, kDot + .6); }
      }
    }
  }
  // The playhead over both plots (the timeline's own line and frame label).
  if (data_.current && *data_.current < n) {
    const double x = camera_x(*data_.current);
    const double bottom = tracks.empty() ? frame.bottom() : track_area.bottom();
    paint_timeline_playhead_line(p, QPointF(x, frame.top()), QPointF(x, bottom));
    if (const auto at = label(*data_.current); !at.isEmpty()) {
      const double w = std::max(30, fontMetrics().horizontalAdvance(at) + 12);
      paint_timeline_playhead_label(p, QRectF(std::clamp(x - w / 2, 0., double(width()) - w), frame.top() - 19, w, 17), data_.frames[*data_.current]);
    }
  }
}

void CameraSolveErrorPlot::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
  if (const auto h = hit(event->position()); h && clicked) clicked(h->camera, h->track);
  event->accept();
}
void CameraSolveErrorPlot::mouseMoveEvent(QMouseEvent* event) {
  const auto h = hit(event->position());
  if (!h || !data_.errors) { if (hovered) hovered({}); return; }
  const auto& f = data_.errors->frames[h->camera];
  QString text = (h->camera < data_.frames.size() && data_.frames[h->camera] >= 0 ? QStringLiteral("Frame %1").arg(data_.frames[h->camera])
                                                                                  : QStringLiteral("Solved frame %1").arg(h->camera)) +
                 QStringLiteral(" · RMS %1 · worst %2 · %3 observations").arg(px(f.rms), px(f.worst)).arg(f.inliers + f.outliers);
  if (f.outliers) text += QStringLiteral(" (%1 outliers)").arg(f.outliers);
  if (f.inliers < core::kCameraSolveFrameInliers) text += QStringLiteral(" · weakly supported: only %1 inliers (its RMS proves nothing)").arg(f.inliers);
  if (h->track)
    if (const auto* track = core::solve_errors_track(*data_.errors, *h->track))
      for (const auto& o : track->observations)
        if (o.camera == h->camera) {
          const auto at = std::ranges::find(data_.tracks, *h->track);
          const auto index = std::size_t(at - data_.tracks.begin());
          const auto record = std::uint32_t(track - data_.errors->solve->tracks.data());
          const auto entry = data_.errors->entry(record, std::uint32_t(&o - track->observations.data()));
          const bool off = data_.disabled && data_.disabled->contains(h->camera, entry), edited = data_.edited && data_.edited->contains(h->camera, entry);
          text += QStringLiteral(" · %1: %2%3%4%5").arg(index < data_.names.size() ? QString::fromStdString(data_.names[index]) : QStringLiteral("Track"), px(o.error),
                                                    o.inlier ? QString() : QStringLiteral(" (outlier: the solve ignores it)"),
                                                    off ? QStringLiteral(" · disabled since the solve") : QString(),
                                                    edited ? QStringLiteral(" · edited since the solve (the residual shows the solved position)") : QString());
        }
  if (hovered) hovered(text);
}
void CameraSolveErrorPlot::contextMenuEvent(QContextMenuEvent* event) {
  const auto h = event->reason() == QContextMenuEvent::Mouse ? hit(event->pos()) : std::optional<Hit>{};
  if (context) {
    if (h) context(h->camera, h->track);
    else if (data_.current) context(*data_.current, std::nullopt);
  }
  event->accept();
}
} // namespace vecto::ui::windows
