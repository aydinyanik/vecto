#include "color_set_bar.hpp"

#include "desktop_shell.hpp"
#include "../tablet_input.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/color_picker_support.hpp"
#include "../windows/paint_color_sets.hpp"
#include "../windows/swatch_drop.hpp"
#include "../windows/ui_theme_colors.hpp"

#include <QtCore/QMimeData>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QDrag>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>

#include <algorithm>
#include <limits>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::application::ColorSets;

namespace {

constexpr int kHeight = 28;
constexpr int kChipWidth = 20;
constexpr int kChipHeight = 24;
constexpr int kInset = 2;        // Room for the current set's outline.
constexpr int kLooseGap = 14;    // Between the loose color and the first set.
constexpr int kSetGap = 10;      // Between sets.
constexpr qreal kRadius = 4.0;
// A chip dragged within this bar: "set index" (set -1 is the loose color).
constexpr char kChipMime[] = "application/x-vecto-color-set-chip";

QColor accent(const QWidget* widget) { return theme_color(QColor(QStringLiteral("#D6924E")), widget); }

QByteArray chip_payload(int set, int index) {
  return QByteArray::number(set) + ' ' + QByteArray::number(index);
}

std::optional<std::pair<int, int>> parse_payload(const QMimeData* mime) {
  if (!mime || !mime->hasFormat(QString::fromLatin1(kChipMime))) return std::nullopt;
  const auto parts = mime->data(QString::fromLatin1(kChipMime)).split(' ');
  if (parts.size() != 2) return std::nullopt;
  bool set_ok = false, index_ok = false;
  const int set = parts[0].toInt(&set_ok);
  const int index = parts[1].toInt(&index_ok);
  if (!set_ok || !index_ok) return std::nullopt;
  return std::pair{set, index};
}

vecto::application::ColorSetColor chip_color(const ColorSets& sets, int set, int index) {
  if (set < 0) return sets.loose();
  return sets.sets()[static_cast<std::size_t>(set)].colors[static_cast<std::size_t>(index)];
}

// The inset ring of the color in use: a dark line under the accent, readable on any color.
void paint_ring(QPainter& painter, QRectF rect, const QWidget* widget) {
  const QRectF ring = rect.adjusted(1.5, 1.5, -1.5, -1.5);
  const qreal radius = ui_corner_radius(2, widget);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor(0, 0, 0, 150), 3.0));
  painter.drawRoundedRect(ring, radius, radius);
  painter.setPen(QPen(accent(widget), 2.0));
  painter.drawRoundedRect(ring, radius, radius);
}

}  // namespace

ColorSetBar::ColorSetBar(DesktopShell& shell, QWidget* parent) : QWidget(parent), shell_(shell) {
  setObjectName(QStringLiteral("ColorSetBar"));
  setAccessibleName(QStringLiteral("Color Sets"));
  setMouseTracking(true);
  setAcceptDrops(true);
  setFixedHeight(kHeight);
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  bind_attribute_help(this, QStringLiteral("ColorSetColor"), {}, QStringLiteral("Color Sets"));
  add_paint_color_sets_listener(this, [this] { changed(); });
  // After the window is complete and before any input: the saved sets paint first.
  QTimer::singleShot(0, this, [] { load_paint_color_sets(); });
}

QSize ColorSetBar::sizeHint() const {
  // The full width of every set: the layout then gives the bar what fits.
  const auto chips = layout(false);
  int right = kInset + kChipHeight;
  for (const auto& chip : chips) right = std::max(right, chip.rect.right() + 1);
  return {right + kInset, kHeight};
}

QSize ColorSetBar::minimumSizeHint() const { return {kInset * 2 + kChipHeight, kHeight}; }

std::vector<ColorSetBar::Chip> ColorSetBar::layout(bool clip) const {
  std::vector<Chip> chips;
  const int top = (kHeight - kChipHeight) / 2;
  chips.push_back({-1, 0, QRect(kInset, top, kChipHeight, kChipHeight)});
  int x = kInset + kChipHeight + kLooseGap;
  // Every set fits or the sets after it are hidden: the bar never wraps or grows.
  const int limit = clip && width() > 0 ? width() - kInset : std::numeric_limits<int>::max();
  const auto& sets = paint_color_sets().sets();
  for (std::size_t set = 0; set < sets.size(); ++set) {
    const int count = static_cast<int>(sets[set].colors.size());
    if (x + count * kChipWidth > limit && set > 0) break;
    for (int index = 0; index < count; ++index)
      chips.push_back({static_cast<int>(set), index, QRect(x + index * kChipWidth, top, kChipWidth, kChipHeight)});
    x += count * kChipWidth + kSetGap;
  }
  return chips;
}

std::vector<QRect> ColorSetBar::group_rects(const std::vector<Chip>& chips) const {
  std::vector<QRect> groups;
  for (const auto& chip : chips) {
    if (chip.set < 0) continue;
    if (static_cast<int>(groups.size()) <= chip.set) groups.resize(static_cast<std::size_t>(chip.set) + 1);
    auto& group = groups[static_cast<std::size_t>(chip.set)];
    group = group.isNull() ? chip.rect : group.united(chip.rect);
  }
  return groups;
}

std::optional<ColorSetBar::Chip> ColorSetBar::chip_at(QPoint point) const {
  for (const auto& chip : layout())
    if (chip.rect.contains(point)) return chip;
  return std::nullopt;
}

void ColorSetBar::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto& sets = paint_color_sets();
  const auto chips = layout();
  const auto groups = group_rects(chips);
  const auto border = theme_color(QColor(QStringLiteral("#4A4C46")), this);
  const auto outline = theme_color(QColor(QStringLiteral("#AEB0AA")), this);
  const bool loose_in_use = sets.loose_active();
  const qreal radius = ui_corner_radius(kRadius, this);

  // The loose color: its own chip with a border, so dark colors read on the bar.
  const auto& loose_rect = chips.front().rect;
  QPainterPath loose;
  loose.addRoundedRect(QRectF(loose_rect), radius, radius);
  painter.fillPath(loose, qt_color(sets.loose().color));
  painter.setPen(QPen(border, 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(loose);
  if (loose_in_use) paint_ring(painter, QRectF(loose_rect), this);

  // Sets: flush chips, rounded only at the set's outer corners.
  for (std::size_t set = 0; set < groups.size(); ++set) {
    const QRectF group = QRectF(groups[set]);
    QPainterPath shape;
    shape.addRoundedRect(group, radius, radius);
    painter.save();
    painter.setClipPath(shape);
    for (const auto& chip : chips)
      if (chip.set == static_cast<int>(set))
        painter.fillRect(chip.rect, qt_color(chip_color(sets, chip.set, chip.index).color));
    painter.restore();
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(border, 1.0));
    painter.drawPath(shape);
    if (sets.current() == set) {
      // The current set: an outline around it, dimmer while the loose color is in use.
      auto pen_color = outline;
      if (loose_in_use) pen_color.setAlphaF(0.45);
      painter.setPen(QPen(pen_color, 1.0));
      painter.drawRoundedRect(group.adjusted(-1.5, -1.5, 1.5, 1.5), radius + 1.5, radius + 1.5);
    }
  }
  if (!loose_in_use && sets.current()) {
    const auto set = static_cast<int>(*sets.current());
    const auto active = static_cast<int>(sets.sets()[*sets.current()].active);
    for (const auto& chip : chips)
      if (chip.set == set && chip.index == active) paint_ring(painter, QRectF(chip.rect), this);
  }
  if (hovered_ && !drop_) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(outline, 1.0));
    const qreal hover_radius = ui_corner_radius(2, this);
    painter.drawRoundedRect(QRectF(hovered_->rect).adjusted(0.5, 0.5, -0.5, -0.5), hover_radius, hover_radius);
  }
  if (drop_) {
    for (const auto& chip : chips) {
      if (chip.set != drop_->set) continue;
      if (drop_->replace && chip.index == drop_->index) {
        paint_ring(painter, QRectF(chip.rect), this);
      } else if (!drop_->replace && (chip.index == drop_->index || chip.index + 1 == drop_->index)) {
        const int x = chip.index == drop_->index ? chip.rect.left() : chip.rect.right() + 1;
        painter.fillRect(QRect(x - 1, chip.rect.top() - 2, 2, chip.rect.height() + 4), accent(this));
        break;
      }
    }
  }
}

void ColorSetBar::set_hovered(std::optional<Chip> chip) {
  if (chip == hovered_) return;
  hovered_ = chip;
  update();
  if (!chip) return;
  const bool loose = chip->set < 0;
  bind_attribute_help(this, loose ? QStringLiteral("ColorSetLooseColor") : QStringLiteral("ColorSetColor"), {},
                      loose ? QStringLiteral("Loose color") : QStringLiteral("Color Set color"));
}

void ColorSetBar::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) {
    QWidget::mousePressEvent(event);
    return;
  }
  pressed_ = chip_at(event->position().toPoint());
  press_position_ = event->position().toPoint();
  press_modifiers_ = event->modifiers();
  event->accept();
}

void ColorSetBar::mouseMoveEvent(QMouseEvent* event) {
  const auto point = event->position().toPoint();
  if (!pressed_ || !(event->buttons() & Qt::LeftButton)) {
    set_hovered(chip_at(point));
    return;
  }
  if ((point - press_position_).manhattanLength() < QApplication::startDragDistance()) return;
  const auto chip = *pressed_;
  pressed_.reset();
  start_drag(chip, (press_modifiers_ | event->modifiers()).testFlag(Qt::ControlModifier) && chip.set >= 0);
}

void ColorSetBar::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !pressed_) {
    QWidget::mouseReleaseEvent(event);
    return;
  }
  const auto chip = *pressed_;
  pressed_.reset();
  if (chip_at(event->position().toPoint()) == chip) click(chip, event->modifiers() | press_modifiers_);
  event->accept();
}

void ColorSetBar::leaveEvent(QEvent* event) {
  set_hovered(std::nullopt);
  QWidget::leaveEvent(event);
}

void ColorSetBar::click(const Chip& chip, Qt::KeyboardModifiers modifiers) {
  const bool shift = modifiers.testFlag(Qt::ShiftModifier);
  if (chip.set < 0) {
    if (shift) {
      report(apply_paint_color_set_toggle([](ColorSets& sets) { return sets.add_loose(); }));
    } else {
      update_paint_color_sets([](ColorSets& sets) {
        if (sets.loose_active()) return false;
        sets.activate_loose();
        return true;
      });
    }
    return;
  }
  const auto set = static_cast<std::size_t>(chip.set);
  const auto index = static_cast<std::size_t>(chip.index);
  if (!shift) {
    update_paint_color_sets([set, index](ColorSets& sets) { return sets.activate(set, index); });
    return;
  }
  // Shift: a color of the current set leaves it; any other color joins it.
  if (paint_color_sets().current() == set) {
    update_paint_color_sets([set, index](ColorSets& sets) { return sets.remove(set, index); });
    return;
  }
  const auto color = chip_color(paint_color_sets(), chip.set, chip.index);
  report(toggle_paint_color_set(color.color, color.swatch));
}

void ColorSetBar::start_drag(const Chip& chip, bool whole_set) {
  const auto& sets = paint_color_sets();
  const auto color = chip_color(sets, chip.set, chip.index).color;
  auto* mime = new QMimeData;
  QPixmap image;
  if (whole_set) {
    // A whole set: one hex color per line, for the Swatches panel.
    QByteArray lines;
    const auto& colors = sets.sets()[static_cast<std::size_t>(chip.set)].colors;
    for (const auto& entry : colors) lines += QByteArray::fromStdString(vecto::core::color_hex(entry.color)) + '\n';
    mime->setData(QString::fromLatin1(kColorSetMimeType), lines);
    image = QPixmap(static_cast<int>(colors.size()) * kChipWidth, kChipHeight);
    QPainter painter(&image);
    for (std::size_t index = 0; index < colors.size(); ++index)
      painter.fillRect(QRect(static_cast<int>(index) * kChipWidth, 0, kChipWidth, kChipHeight), qt_color(colors[index].color));
  } else {
    // One color: it also drops onto canvas objects, ramps and the Swatches panel.
    mime->setData(QString::fromLatin1(kChipMime), chip_payload(chip.set, chip.index));
    mime->setData(QString::fromLatin1(kSwatchColorMimeType), QByteArray::fromStdString(vecto::core::color_hex(color)));
    mime->setText(QString::fromStdString(vecto::core::color_hex(color)));
    image = QPixmap(kChipWidth, kChipHeight);
    image.fill(qt_color(color));
  }
  set_hovered(std::nullopt);
  QPointer<QDrag> drag = new QDrag(this);
  drag->setMimeData(mime);
  drag->setPixmap(image);
  const QPointer<ColorSetBar> alive = this;
  const auto result = drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
  if (drag) drag->deleteLater();
  if (!alive) return;
  drop_.reset();
  update();
  // Dropped nowhere off the bar: the color (or set) leaves. The loose color stays.
  if (result != Qt::IgnoreAction || chip.set < 0) return;
  if (rect().contains(mapFromGlobal(vecto::ui::TabletInput::cursor_position()))) return;
  const auto set = static_cast<std::size_t>(chip.set);
  const auto index = static_cast<std::size_t>(chip.index);
  // The sets may have changed during the drag: remove only the same color.
  if (set >= paint_color_sets().sets().size()) return;
  if (whole_set) {
    update_paint_color_sets([set](ColorSets& sets) { return sets.remove_set(set); });
    shell_.show_status(QStringLiteral("Color Set removed."));
    return;
  }
  const auto& colors = paint_color_sets().sets()[set].colors;
  if (index >= colors.size() || colors[index].color != color) return;
  update_paint_color_sets([set, index](ColorSets& sets) { return sets.remove(set, index); });
}

std::optional<ColorSetBar::DropTarget> ColorSetBar::drop_target(QPoint point, int source_set) const {
  const auto chips = layout();
  for (const auto& chip : chips) {
    if (chip.set < 0) continue;
    // A set color moves only within its own set; the loose color drops into any set.
    if (source_set >= 0 && chip.set != source_set) continue;
    const auto& rect = chip.rect;
    if (point.x() < rect.left() - kSetGap / 2 || point.x() > rect.right() + kSetGap / 2) continue;
    if (point.x() < rect.left() || point.x() > rect.right()) {
      // In the gap beside a set's first or last color.
      const bool before = point.x() < rect.left();
      const auto& set = paint_color_sets().sets()[static_cast<std::size_t>(chip.set)];
      if (before && chip.index != 0) continue;
      if (!before && chip.index + 1 != static_cast<int>(set.colors.size())) continue;
      return DropTarget{chip.set, before ? 0 : chip.index + 1, false};
    }
    const int third = rect.width() / 3;
    if (source_set < 0 && point.x() >= rect.left() + third && point.x() <= rect.right() - third)
      return DropTarget{chip.set, chip.index, true};
    const bool after = point.x() > rect.center().x();
    return DropTarget{chip.set, chip.index + (after ? 1 : 0), false};
  }
  return std::nullopt;
}

void ColorSetBar::dragEnterEvent(QDragEnterEvent* event) {
  if (event->source() != this || !parse_payload(event->mimeData())) {
    QWidget::dragEnterEvent(event);
    return;
  }
  event->setDropAction(Qt::MoveAction);
  event->accept();
}

void ColorSetBar::dragMoveEvent(QDragMoveEvent* event) {
  const auto payload = event->source() == this ? parse_payload(event->mimeData()) : std::nullopt;
  const auto target = payload ? drop_target(event->position().toPoint(), payload->first) : std::nullopt;
  if (target != drop_) {
    drop_ = target;
    update();
  }
  // Accept everywhere on the bar so a drop between targets never removes the color.
  if (!payload) {
    event->ignore();
    return;
  }
  event->setDropAction(Qt::MoveAction);
  event->accept();
}

void ColorSetBar::dragLeaveEvent(QDragLeaveEvent* event) {
  drop_.reset();
  update();
  QWidget::dragLeaveEvent(event);
}

void ColorSetBar::dropEvent(QDropEvent* event) {
  const auto payload = event->source() == this ? parse_payload(event->mimeData()) : std::nullopt;
  if (!payload) {
    event->ignore();
    return;
  }
  const auto target = drop_target(event->position().toPoint(), payload->first);
  drop_.reset();
  event->setDropAction(Qt::MoveAction);
  event->accept();
  update();
  if (!target) return;
  const auto [source_set, source_index] = *payload;
  const auto set = static_cast<std::size_t>(target->set);
  const auto index = static_cast<std::size_t>(target->index);
  if (source_set < 0) {
    if (target->replace) {
      update_paint_color_sets([set, index](ColorSets& sets) { return sets.replace_with_loose(set, index); });
      return;
    }
    const auto& colors = paint_color_sets().sets()[set].colors;
    if (colors.size() >= vecto::application::kColorSetMaximumColors) {
      report(QStringLiteral("A Color Set holds up to %1 colors. Remove one first.")
                 .arg(vecto::application::kColorSetMaximumColors));
      return;
    }
    update_paint_color_sets([set, index](ColorSets& sets) { return sets.insert_loose(set, index); });
    return;
  }
  const auto from = static_cast<std::size_t>(source_index);
  update_paint_color_sets([set, from, index](ColorSets& sets) { return sets.move(set, from, index); });
}

void ColorSetBar::report(const QString& message) {
  if (!message.isEmpty()) shell_.show_warning(message);
}

void ColorSetBar::changed() {
  updateGeometry();
  // The hovered chip may be gone.
  if (hovered_) hovered_ = chip_at(hovered_->rect.center());
  update();
}

}  // namespace vecto_desktop
