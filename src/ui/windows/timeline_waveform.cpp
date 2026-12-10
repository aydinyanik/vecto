#include "timeline_waveform.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/audio_clip_level.hpp"
#include "vecto/core/audio_stream.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::ui::windows {
namespace {
const core::ImageIntent* audio_clip(const core::Document& document, const core::Uuid& id) {
  const auto* image = document.raster.find_image(id);
  return image && core::is_editorial_audio(*image) ? image : nullptr;
}

bool on_artboard_clock(const core::Document& document, core::Uuid id) {
  while (const auto parent = document.parent_of(id)) {
    if (const auto* group = document.find_group(*parent); group && group->composition) return false;
    id = *parent;
  }
  return true;
}
}  // namespace

TimelineWaveform::TimelineWaveform(core::EditorServices& editor, std::function<double(double)> frame_at)
    : editor_(editor), frame_at_(std::move(frame_at)), pending_(std::make_unique<QTimer>()) {
  pending_->setSingleShot(true);
  pending_->setInterval(250);
  QObject::connect(pending_.get(), &QTimer::timeout, [this] { if (updated) updated(); });
}

TimelineWaveform::~TimelineWaveform() = default;

void TimelineWaveform::prune() {
  const auto generation = editor_.session.document_session_generation();
  if (document_session_ != generation) {
    envelopes_.clear();
    pending_->stop();
    document_session_ = generation;
  }
  const auto& document = editor_.session.document();
  // Cache destruction cancels and joins any preparation before releasing its
  // document snapshot. The callback timer stays alive throughout pruning.
  std::erase_if(envelopes_, [&](const auto& entry) {
    return !audio_clip(document, core::Uuid{entry.first});
  });
}

bool TimelineWaveform::audio_source(const core::Uuid& id) const {
  return core::is_dialogue_source(editor_.session.document(), id);
}

// Editorial clips draw their source peaks faintly and their effective level (Clip Gain and
// Gain FX, including Fields) on top; columns above 0 dBFS use the warning colour.
void TimelineWaveform::paint_effective(QPainter& painter, const core::Uuid& clip, QRectF area, QColor color,
                                       Qt::Orientation time_axis) {
  const bool vertical = time_axis == Qt::Vertical;
  const double begin = vertical ? area.top() : area.left(), length = vertical ? area.height() : area.width();
  if (length <= 0) return;
  const double fps = editor_.timeline.active_timeline().fps;
  const double step = 1.0 / (painter.device() ? painter.device()->devicePixelRatioF() : 1.0);
  const double first = frame_at_(begin) / fps, last = frame_at_(begin + length) / fps;
  const auto columns = std::size_t(std::ceil(length / step));
  auto& cache = envelopes_[clip.text()];
  if (!cache) cache = std::make_unique<core::AudioClipLevelEnvelopeCache>();
  // A graph-driven Clip Gain is prepared on a worker; the last envelope stays visible
  // at its own interval meanwhile, and the finished one repaints.
  const auto shown = cache->query_or_prepare(editor_.session.document(), clip, first, last, columns,
      [timer = pending_.get(), this] {
        QMetaObject::invokeMethod(timer, [this] { if (updated) updated(); }, Qt::QueuedConnection);
      });
  if (!shown.envelope) return;
  const auto& envelope = *shown.envelope;
  if (envelope.peaks_pending && !pending_->isActive()) pending_->start();
  const double mid = vertical ? area.center().x() : area.center().y();
  const double half = (vertical ? area.width() : area.height()) / 2, sign = vertical ? 1 : -1;
  const auto line = [&](double t, double a, double b) {
    const double a_edge = mid + sign * std::clamp(a, -1.0, 1.0) * half, b_edge = mid + sign * std::clamp(b, -1.0, 1.0) * half;
    const double low = std::min({mid - 0.5, a_edge, b_edge}), high = std::max({mid + 0.5, a_edge, b_edge});
    return vertical ? QLineF(low, t, high, t) : QLineF(t, low, t, high);
  };
  std::vector<QLineF> source, effective, clipped;
  const auto count = double(envelope.samples.size());
  for (std::size_t i = 0; i < envelope.samples.size(); ++i) {
    const auto& sample = envelope.samples[i];
    double t = begin + (double(i) + 0.5) * length / count;
    if (shown.stale) {
      const double seconds = std::lerp(shown.first_seconds, shown.last_seconds, (double(i) + 0.5) / count);
      t = begin + (seconds - first) / (last - first) * length;
      if (!(t >= begin && t <= begin + length)) continue;
    }
    source.push_back(line(t, sample.source_maximum, sample.source_minimum));
    (sample.clips ? clipped : effective).push_back(line(t, sample.maximum, sample.minimum));
  }
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, false);
  auto faint = color; faint.setAlphaF(color.alphaF() * 0.35f);
  painter.setPen(QPen(faint, step)); painter.drawLines(source.data(), int(source.size()));
  painter.setPen(QPen(color, step)); painter.drawLines(effective.data(), int(effective.size()));
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#E2534A"))), step)); painter.drawLines(clipped.data(), int(clipped.size()));
  // An effect tail (Delay, ...) rings on past the out-point: a faint wedge tapering to its end.
  if (envelope.tail_seconds > 0. && last > first) {
    const auto at = [&](double seconds) { return begin + (seconds - first) / (last - first) * length; };
    const double from = at(envelope.clip_end_seconds), to = at(envelope.clip_end_seconds + envelope.tail_seconds);
    if (to > begin && from < begin + length) {
      const double reach = half * 0.6;
      const QPolygonF wedge = vertical
          ? QPolygonF({QPointF(mid - reach, from), QPointF(mid + reach, from), QPointF(mid, to)})
          : QPolygonF({QPointF(from, mid - reach), QPointF(from, mid + reach), QPointF(to, mid)});
      auto tail = color; tail.setAlphaF(color.alphaF() * 0.22f);
      painter.setRenderHint(QPainter::Antialiasing, true);
      painter.setPen(Qt::NoPen); painter.setBrush(tail); painter.drawPolygon(wedge);
    }
  }
  painter.restore();
}

void TimelineWaveform::paint(QPainter& painter, const core::Uuid& source, QRectF area, QColor color,
                             Qt::Orientation time_axis) {
  const auto& document = editor_.session.document();
  if (!on_artboard_clock(document, source)) return;
  std::shared_ptr<const core::SoundAudioData> data;
  std::function<std::optional<double>(double)> map;
  if (audio_clip(document, source)) { paint_effective(painter, source, area, color, time_axis); return; }
  if (const auto* sound = document.find_sound(source)) {
    data = editor_.frame.sound_audio(sound->sound_audio.source);
    if (data) map = [&data = *data, intent = sound->sound_audio](double seconds) { return core::sound_audio_time(data, intent, seconds); };
  }
  const bool vertical = time_axis == Qt::Vertical;
  const double begin = vertical ? area.top() : area.left(), length = vertical ? area.height() : area.width();
  if (!data || !map || length <= 0) return;
  if (data->peaks.empty() && !(data->stream && data->stream->peaks())) {
    if (data->stream && !pending_->isActive()) pending_->start();
    return;
  }
  const double fps = editor_.timeline.active_timeline().fps;
  const double step = 1.0 / (painter.device() ? painter.device()->devicePixelRatioF() : 1.0);
  const double first = frame_at_(begin);
  const double frames_per_px = (frame_at_(begin + 100) - first) / 100;
  // Amplitude runs across the time axis: up in a row, rightwards in a column.
  const double mid = vertical ? area.center().x() : area.center().y();
  const double half = (vertical ? area.width() : area.height()) / 2, sign = vertical ? 1 : -1;
  std::vector<QLineF> columns;
  columns.reserve(std::size_t(length / step) + 1);
  for (double t = begin; t < begin + length; t += step) {
    const double start = (first + (t - begin) * frames_per_px) / fps;
    const auto a = map(start), b = map(start + step * frames_per_px / fps);
    if (!a || !b) continue;
    const auto peak = core::sound_peak_range(*data, std::min(*a, *b), std::max(*a, *b));
    if (!peak) continue;
    const double a_edge = mid + sign * peak->maximum * half, b_edge = mid + sign * peak->minimum * half;
    const double low = std::min({mid - 0.5, a_edge, b_edge}), high = std::max({mid + 0.5, a_edge, b_edge});
    columns.push_back(vertical ? QLineF(low, t, high, t) : QLineF(t, low, t, high));
  }
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, false);
  painter.setPen(QPen(color, step));
  painter.drawLines(columns.data(), int(columns.size()));
  painter.restore();
}
}  // namespace vecto::ui::windows
