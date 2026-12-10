#include "motion_bake_preview.hpp"

namespace vecto::ui::windows {

MotionBakePreview::MotionBakePreview(QWidget* parent)
  : QWidget(parent) {
  setObjectName(QStringLiteral("motionBakePreview")); setMinimumSize(320, 180);
  setAccessibleName(QStringLiteral("Source and baked motion comparison"));
  setToolTip(QStringLiteral("Dashed grey: procedural source. Orange: baked curve and key diamonds. This previews curves, not scene playback."));
}

void MotionBakePreview::clear(QString message) {
  empty_message_ = std::move(message);
  source_.clear(); baked_.clear(); keys_.clear(); rebuild();
  setAccessibleDescription(QStringLiteral("No current bake preview"));
}

void MotionBakePreview::compare(const core::MotionBakeResult& result, std::size_t index) {
  clear();
  if (!result.candidate || !result.request.source || index >= result.tracks.size()) return;
  const auto& range = result.tracks[index];
  const auto* source = result.request.source->find_container_animation_track(range.track);
  const auto* baked = result.candidate->find_container_animation_track(range.track);
  if (!source || !baked || range.last <= range.first) return;
  first_ = range.first; last_ = range.last;
  low_ = std::numeric_limits<double>::infinity(); high_ = -low_;
  constexpr int samples = 768;
  for (int i = 0; i <= samples; ++i) {
    const double frame = std::lerp(first_, last_, i / double(samples));
    const auto a = core::sample_track(*source, frame), b = core::sample_track(*baked, frame);
    if (!a || !b) { clear(); return; }
    const double av = std::get<double>(*a), bv = std::get<double>(*b);
    source_.emplace_back(frame, av); baked_.emplace_back(frame, bv);
    low_ = std::min({low_, av, bv}); high_ = std::max({high_, av, bv});
  }
  const auto begin = std::ranges::lower_bound(baked->keys, first_, {}, &core::AnimationKey::frame);
  const auto end = std::ranges::upper_bound(baked->keys, last_, {}, &core::AnimationKey::frame);
  const auto count = static_cast<std::size_t>(end - begin);
  const auto stride = std::max<std::size_t>(1, (count + 2047) / 2048);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& key = begin[static_cast<std::ptrdiff_t>(i)];
    const double value = std::get<double>(key.value);
    low_ = std::min(low_, value); high_ = std::max(high_, value);
    if (i % stride == 0) keys_.emplace_back(key.frame, value);
  }
  if (count) keys_.emplace_back(std::prev(end)->frame, std::get<double>(std::prev(end)->value));
  setAccessibleDescription(QStringLiteral("Source dashed grey; baked orange. %1 keys in range. %2")
      .arg(count).arg(stride > 1 ? QStringLiteral("Marker display subsampled; all keys remain in the bake.") : QString{}));
  rebuild();
}

void MotionBakePreview::resizeEvent(QResizeEvent*) { rebuild(); }

void MotionBakePreview::paintEvent(QPaintEvent*) {
  QPainter p(this); p.fillRect(rect(), QColor("#191919")); p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QColor("#b0b0b0"));
  if (source_.empty()) { p.drawText(rect(), Qt::AlignCenter, empty_message_); return; }
  p.drawText(QRectF(10, 3, width() - 20, 24), Qt::AlignLeft | Qt::AlignVCenter,
      QStringLiteral("Source (dashed) / Baked + keys (orange)"));
  p.setPen(QPen(QColor("#aaaaaa"), 2, Qt::DashLine)); p.drawPath(source_path_);
  p.setPen(QPen(QColor("#e8a05b"), 1.5)); p.drawPath(baked_path_);
  p.setBrush(QColor("#e8a05b")); p.drawPath(markers_);
  p.setPen(QColor("#999999"));
  p.drawText(QRectF(10, height() - 24, width() - 20, 22), Qt::AlignLeft,
      QStringLiteral("%1 → %2 F").arg(first_, 0, 'g', 10).arg(last_, 0, 'g', 10));
}

void MotionBakePreview::rebuild() {
  source_path_ = {}; baked_path_ = {}; markers_ = {};
  if (!source_.empty()) {
    const double padding = std::max(1e-6, (high_ - low_) * .08);
    const auto point = [&](QPointF at) {
      return QPointF(12 + (at.x() - first_) / (last_ - first_) * std::max(1, width() - 24),
          height() - 30 - (at.y() - low_ + padding) / (high_ - low_ + 2 * padding) * std::max(1, height() - 62));
    };
    const auto build = [&](QPainterPath& path, const auto& values) {
      path.moveTo(point(values.front()));
      for (std::size_t i = 1; i < values.size(); ++i) path.lineTo(point(values[i]));
    };
    build(source_path_, source_); build(baked_path_, baked_);
    for (const auto& key : keys_) {
      const auto p = point(key);
      markers_.moveTo(p + QPointF(0, -3)); markers_.lineTo(p + QPointF(3, 0));
      markers_.lineTo(p + QPointF(0, 3)); markers_.lineTo(p + QPointF(-3, 0)); markers_.closeSubpath();
    }
  }
  update();
}

}  // namespace vecto::ui::windows
