#include "keyframe_marker.hpp"

namespace vecto::ui::windows {

KeyframeShape keyframe_shape(const core::AnimationKey& key,
                                   core::AnimationInterpolation interpolation) {
  if (interpolation == core::AnimationInterpolation::step) return KeyframeShape::hold;
  if (interpolation == core::AnimationInterpolation::linear) return KeyframeShape::linear;
  return key.tangents.mode == core::AnimationTangentMode::automatic
      ? KeyframeShape::automatic : KeyframeShape::bezier;
}

KeyframeMarker keyframe_marker(const core::AnimationTrack& track, std::size_t index) {
  const auto& key = track.keys[index];
  const auto incoming = index ? track.keys[index-1].interpolation : key.interpolation;
  return {keyframe_shape(key, incoming), keyframe_shape(key, key.interpolation)};
}

QColor animation_channel_color(std::string_view property) {
  if (property.ends_with(".x") || property.ends_with("_x")) return QColor("#bd7e79");
  if (property.ends_with(".y") || property.ends_with("_y")) return QColor("#88aa83");
  return QColor("#819fc1");
}

QPainterPath keyframe_marker_path(KeyframeMarker marker, QPointF center, double radius) {
  QPainterPath path;
  const auto half = [&](KeyframeShape shape, double side) {
    const auto at = [&](double x, double y) { return center + QPointF(x*radius*side, y*radius); };
    path.moveTo(at(0,-1));
    if (shape == KeyframeShape::automatic) {
      path.cubicTo(at(.5523,-1), at(1,-.5523), at(1,0));
      path.cubicTo(at(1,.5523), at(.5523,1), at(0,1));
    } else if (shape == KeyframeShape::hold) {
      path.lineTo(at(1,-1)); path.lineTo(at(1,1)); path.lineTo(at(0,1));
    } else if (shape == KeyframeShape::bezier) {
      path.lineTo(at(1,-1)); path.lineTo(at(.42,0));
      path.lineTo(at(1,1)); path.lineTo(at(0,1));
    } else {
      path.lineTo(at(1,0)); path.lineTo(at(0,1));
    }
  };
  // Trace one continuous outer contour, never stroke the center seam between halves.
  half(marker.incoming,-1);
  QPainterPath left = path; path = {};
  half(marker.outgoing,1);
  left.connectPath(path.toReversed()); left.closeSubpath();
  return left;
}

void paint_keyframe_marker(QPainter& p, QPointF center, KeyframeMarker marker,
                                  QColor color, bool selected, double radius) {
  p.save(); p.setRenderHint(QPainter::Antialiasing);
  const auto path = keyframe_marker_path(marker,center,radius);
  // Dark outer separation keeps filled keys legible where they cross a curve.
  p.setPen(QPen(QColor("#171717"), selected ? 4 : 3)); p.setBrush(color); p.drawPath(path);
  p.setPen(QPen(selected ? QColor("#fff4ea") : color.lighter(120), selected ? 2 : 1.3));
  p.drawPath(path);
  if (marker.incoming == KeyframeShape::mixed || marker.outgoing == KeyframeShape::mixed) {
    p.setPen(QPen(QColor("#171717"),1.5));
    p.drawLine(center+QPointF(-2,-1),center+QPointF(2,-1));
    p.drawLine(center+QPointF(-2,2),center+QPointF(2,2));
  }
  p.restore();
}

void KeyframeMarkerSprites::paint(QPainter& p, QPointF center, KeyframeMarker marker, QColor color, bool selected) {
  const double dpr = p.device()->devicePixelRatioF();
  const QPointF device = center * dpr;
  const QPointF base(std::floor(device.x()), std::floor(device.y()));
  const QPointF phase = device - base;
  // Radius 6 plus half of the widest (4 px) outline, with a device-pixel margin.
  const int half = static_cast<int>(std::ceil(9 * dpr)) + 2;
  const Key key{marker.incoming, marker.outgoing, color.rgba(), selected,
      int(std::lround(phase.x() * 64)), int(std::lround(phase.y() * 64)), dpr};
  auto found = sprites_.find(key);
  if (found == sprites_.end()) {
    if (sprites_.size() >= 256) sprites_.clear();
    QImage sprite(2 * half, 2 * half, QImage::Format_ARGB32_Premultiplied);
    sprite.fill(Qt::transparent);
    {
      QPainter s(&sprite);
      s.translate(QPointF(half, half) + phase); s.scale(dpr, dpr);
      paint_keyframe_marker(s, {}, marker, color, selected);
    }
    sprite.setDevicePixelRatio(dpr);
    found = sprites_.emplace(key, std::move(sprite)).first;
  }
  p.drawImage(QPointF((base.x() - half) / dpr, (base.y() - half) / dpr), found->second);
}

void KeyframeItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
           const QModelIndex& index) const {
  QStyledItemDelegate::paint(painter, option, index);
  if (!index.data(kKeyframeIncomingRole).isValid()) return;
  const KeyframeMarker marker{static_cast<KeyframeShape>(index.data(kKeyframeIncomingRole).toInt()),
      static_cast<KeyframeShape>(index.data(kKeyframeOutgoingRole).toInt())};
  paint_keyframe_marker(*painter, option.rect.center(), marker,
      index.data(kKeyframeColorRole).value<QColor>(), option.state.testFlag(QStyle::State_Selected));
  const auto count = index.data(kKeyframeIdsRole).toStringList().size();
  if (count > 1) {
    painter->save(); auto font = option.font; font.setPointSizeF(7); painter->setFont(font);
    painter->setPen(QColor("#DDDDDD"));
    painter->drawText(option.rect.adjusted(0, 0, -1, 0), Qt::AlignTop | Qt::AlignRight,
        count > 9 ? QStringLiteral("9+") : QString::number(count));
    painter->restore();
  }
}

}  // namespace vecto::ui::windows
