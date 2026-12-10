#pragma once

#include "vecto/core/animation.hpp"
#include "vecto/core/document_properties.hpp"
#include <QtCore/QStringList>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QStyle>
#include <cmath>
#include <map>
#include <tuple>

namespace vecto::ui::windows {

enum class KeyframeShape { linear, automatic, bezier, hold, mixed };
struct KeyframeMarker {
  KeyframeShape incoming{}, outgoing{};
  friend bool operator==(const KeyframeMarker&, const KeyframeMarker&) = default;
};

KeyframeShape keyframe_shape(const core::AnimationKey& key,
                                   core::AnimationInterpolation interpolation);

KeyframeMarker keyframe_marker(const core::AnimationTrack& track, std::size_t index);

QColor animation_channel_color(std::string_view property);

QPainterPath keyframe_marker_path(KeyframeMarker marker, QPointF center, double radius = 6);

void paint_keyframe_marker(QPainter& p, QPointF center, KeyframeMarker marker,
                                  QColor color, bool selected, double radius = 6);

// Dense strips can place a marker in every pixel column. Each variant is stroked
// once per device-pixel phase, then blitted at an integer device offset: the same
// pixels as painting directly (source-over is associative) without re-stroking.
// Requires a painter whose only transform is the device-pixel-ratio scale.
class KeyframeMarkerSprites final {
 public:
  void paint(QPainter& p, QPointF center, KeyframeMarker marker, QColor color, bool selected);
 private:
  using Key = std::tuple<KeyframeShape, KeyframeShape, QRgb, bool, int, int, double>;
  std::map<Key, QImage> sprites_;
};

inline constexpr int kKeyframeIncomingRole = Qt::UserRole + 2;
inline constexpr int kKeyframeOutgoingRole = Qt::UserRole + 3;
inline constexpr int kKeyframeColorRole = Qt::UserRole + 4;
inline constexpr int kKeyframeIdsRole = Qt::UserRole + 5;
inline constexpr int kKeyframeFrameRole = Qt::UserRole + 6;

class KeyframeItemDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override;
};
} // namespace vecto::ui::windows
