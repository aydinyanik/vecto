#include "swatch_chip_grid.hpp"
#include "../tablet_input.hpp"
#include <QtCore/QPointer>
#include "attribute_help.hpp"
#include "asset_drag_drop.hpp"
#include "ui_theme_colors.hpp"
#include "attribute_tooltips.hpp"
#include "command_search_popup.hpp"

#include "color_picker_support.hpp"
#include "swatch_drop.hpp"
#include "swatch_link_ui.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/gradient_color.hpp"

#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>

#include <algorithm>

namespace vecto::ui::windows {
void select_resource_chip(std::vector<core::Uuid>& selected,const core::Uuid& id,Qt::KeyboardModifiers modifiers) {
  if(modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::MetaModifier)) {
    if(const auto found=std::ranges::find(selected,id);found!=selected.end())selected.erase(found);
    else selected.push_back(id);
  } else selected={id};
}

namespace {
constexpr int kSpacing = 4;
constexpr int kMargin = 2;
constexpr int kFlushMargin = 3;  // Room for the hover ring drawn outside a flush chip.
constexpr int kTileSpacing = 8;
constexpr int kTileMinimum = 112;
constexpr int kStar = 18;
}  // namespace

SwatchChipGrid::SwatchChipGrid(Callbacks callbacks, bool accepts_swatches, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)), accepts_swatches_(accepts_swatches) {
  setMouseTracking(true);
  setAcceptDrops(accepts_swatches_);
  // Keep a pen drag from a chip alive while it crosses onto the native canvas surface.
  TabletInput::enable_mouse_capture(*this);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  setFocusPolicy(Qt::NoFocus);
}

void SwatchChipGrid::setChips(std::vector<SwatchChip> chips, bool list, bool large) {
  const bool layout_changed = list != list_ || large != large_ || chips.size() != chips_.size();
  chips_ = std::move(chips); list_ = list; large_ = large;
  if (hovered_ >= static_cast<int>(chips_.size())) hovered_ = -1;
  if (layout_changed) updateGeometry();
  update();
}

void SwatchChipGrid::setThumbnail(int index, const QImage& image) {
  if (index < 0 || std::size_t(index) >= chips_.size() || chips_[std::size_t(index)].thumbnail == image) return;
  chips_[std::size_t(index)].thumbnail = image; update(chipRect(index));
}

void SwatchChipGrid::setFlush(bool flush) {
  if (flush == flush_) return;
  flush_ = flush;
  updateGeometry();
  update();
}

int SwatchChipGrid::spacing() const noexcept { return flushGrid() ? 0 : kSpacing; }

int SwatchChipGrid::margin() const noexcept { return flushGrid() ? kFlushMargin : kMargin; }

int SwatchChipGrid::flushCell(int width) const {
  return std::max(1, (width - 2 * margin()) / columns(width));
}

void SwatchChipGrid::setTileColumns(int columns) {
  tile_columns_ = std::max(0, columns);
  updateGeometry();
  update();
}

int SwatchChipGrid::columns(int width) const {
  if (tile_columns_ > 0)
    return std::clamp((width - 2 * margin() + kTileSpacing) / (kTileMinimum + kTileSpacing), 1, tile_columns_);
  if (flushGrid()) return std::max(1, (width - 2 * margin()) / chipSize());
  return list_ ? 1 : std::max(1, (width - 2 * margin() + kSpacing) / (chipSize() + kSpacing));
}

int SwatchChipGrid::tileWidth(int width) const {
  const int cols = columns(width);
  return std::max(1, (width - 2 * margin() - (cols - 1) * kTileSpacing) / cols);
}

int SwatchChipGrid::tileTextHeight() const { return 2 * fontMetrics().height() + 6; }

int SwatchChipGrid::rowHeight() const {
  if (tile_columns_ > 0) return tileWidth(width()) * 9 / 16 + tileTextHeight();
  if (flushGrid()) return flushCell(width());
  return list_ ? std::max(chipSize(), 22) + 2 : chipSize();
}

int SwatchChipGrid::heightForWidth(int width) const {
  if (chips_.empty()) return 0;
  const int count = static_cast<int>(chips_.size());
  const int rows = (count + columns(width) - 1) / columns(width);
  if (tile_columns_ > 0)
    return 2 * margin() + rows * (tileWidth(width) * 9 / 16 + tileTextHeight()) + (rows - 1) * kTileSpacing;
  if (flushGrid()) return 2 * margin() + rows * flushCell(width);
  return 2 * margin() + rows * rowHeight() + (rows - 1) * (list_ ? 1 : kSpacing);
}

QSize SwatchChipGrid::sizeHint() const { return {160, heightForWidth(std::max(width(), 160))}; }

QSize SwatchChipGrid::minimumSizeHint() const { return {chipSize() + 2 * margin(), heightForWidth(std::max(width(), 60))}; }

QRect SwatchChipGrid::chipRect(int index) const {
  const int cols = columns(width());
  const int row = index / cols, col = index % cols;
  if (tile_columns_ > 0) {
    const int tile = tileWidth(width());
    return {margin() + col * (tile + kTileSpacing), margin() + row * (rowHeight() + kTileSpacing), tile, rowHeight()};
  }
  if (flushGrid()) {
    // Column edges spread the remainder so the palette fills the row exactly.
    const int span = width() - 2 * margin();
    const int left = margin() + col * span / cols;
    const int right = margin() + (col + 1) * span / cols;
    const int cell = flushCell(width());
    return {left, margin() + row * cell, right - left, cell};
  }
  const int y = margin() + row * (rowHeight() + (list_ ? 1 : kSpacing));
  if (list_) return {margin(), y, width() - 2 * margin(), rowHeight()};
  return {margin() + col * (chipSize() + kSpacing), y, chipSize(), chipSize()};
}

int SwatchChipGrid::indexAt(QPoint point) const {
  for (int i = 0; i < static_cast<int>(chips_.size()); ++i)
    if (chipRect(i).contains(point)) return i;
  return -1;
}

std::pair<int, bool> SwatchChipGrid::dropTarget(QPoint point) const {
  const int count = static_cast<int>(chips_.size());
  for (int i = 0; i < count; ++i) {
    const auto rect = chipRect(i);
    const auto hit = list_ ? QRect(rect.left(), rect.top() - 1, rect.width(), rect.height() + 2)
                           : rect.adjusted(-spacing() / 2, -spacing() / 2, spacing() / 2, spacing() / 2);
    if (!hit.contains(point)) continue;
    // The central half replaces; the leading/trailing quarters insert.
    const double t = list_ ? (point.y() - rect.top()) / std::max(1.0, double(rect.height()))
                           : (point.x() - rect.left()) / std::max(1.0, double(rect.width()));
    if (t > 0.25 && t < 0.75) return {i, true};
    return {t <= 0.25 ? i : i + 1, false};
  }
  return {count, false};
}

QPainterPath SwatchChipGrid::chipPath(int index, QRect swatch) const {
  QPainterPath path;
  if (!flushGrid()) {
    const qreal chip_radius = ui_corner_radius(3, this);
    path.addRoundedRect(QRectF(swatch).adjusted(0.5, 0.5, -0.5, -0.5), chip_radius, chip_radius);
    return path;
  }
  // A corner is rounded only where the palette has no neighbour on either side of it.
  const int count = static_cast<int>(chips_.size());
  const int cols = columns(width());
  const int col = index % cols;
  const bool no_left = col == 0;
  const bool no_right = col == cols - 1 || index == count - 1;
  const bool no_above = index < cols;
  const bool no_below = index + cols >= count;
  const double radius = ui_corner_radius(large_ ? 7.0 : 5.0, this);
  const QRectF r(swatch);
  const double tl = no_left && no_above ? radius : 0.0;
  const double tr = no_right && no_above ? radius : 0.0;
  const double br = no_right && no_below ? radius : 0.0;
  const double bl = no_left && no_below ? radius : 0.0;
  path.moveTo(r.left() + tl, r.top());
  path.lineTo(r.right() - tr, r.top());
  if (tr > 0) path.arcTo(r.right() - 2 * tr, r.top(), 2 * tr, 2 * tr, 90, -90);
  path.lineTo(r.right(), r.bottom() - br);
  if (br > 0) path.arcTo(r.right() - 2 * br, r.bottom() - 2 * br, 2 * br, 2 * br, 0, -90);
  path.lineTo(r.left() + bl, r.bottom());
  if (bl > 0) path.arcTo(r.left(), r.bottom() - 2 * bl, 2 * bl, 2 * bl, 270, -90);
  path.lineTo(r.left(), r.top() + tl);
  if (tl > 0) path.arcTo(r.left(), r.top(), 2 * tl, 2 * tl, 180, -90);
  path.closeSubpath();
  return path;
}

void SwatchChipGrid::paintChip(QPainter& painter, QRect rect, const SwatchChip& chip, int index) const {
  const QRect swatch = list_ ? QRect(rect.left() + 2, rect.top() + (rect.height() - chipSize()) / 2,
                                     chipSize(), chipSize()) : rect;
  const bool flush = flushGrid();
  // Flush chips reach 1 px under the chip to their right and below. That chip is
  // painted later and covers the overlap, so the antialiased shared edge blends
  // against a neighbour instead of the panel and no hairline gap shows (fractional
  // display scales put chip edges between device pixels). Outer edges stay put.
  QRect fill = swatch;
  if (flush) {
    const int count = static_cast<int>(chips_.size());
    const int cols = columns(width());
    if (index % cols != cols - 1 && index + 1 < count) fill.setRight(fill.right() + 1);
    if (index + cols < count) fill.setBottom(fill.bottom() + 1);
  }
  const QPainterPath clip = chipPath(index, fill);
  // Flush chips keep their corner badges inside the palette's rounded corners.
  if (flush) {
    painter.save();
    painter.setClipPath(clip, Qt::IntersectClip);
  }
  paint_checkerboard(painter, clip, fill, large_ ? 7 : 6);
  if (!chip.thumbnail.isNull()) {
    if (chip.source == SwatchChip::Source::material || chip.source == SwatchChip::Source::resource)
      painter.fillPath(clip, theme_color(QColor(QStringLiteral("#26282B")), this));
    painter.save(); painter.setClipPath(clip); painter.drawImage(swatch,chip.thumbnail); painter.restore();
  } else if (chip.stops.size() >= 2) {  // SWATCH-002 gradient chip: a left-to-right ramp.
    QLinearGradient ramp(swatch.topLeft(), swatch.topRight());
    for (const auto& stop : core::linearized_gradient_stops(chip.stops))
      ramp.setColorAt(std::clamp(stop.offset, 0.0, 1.0), qt_color(stop.color));
    painter.fillPath(clip, ramp);
  } else {
    painter.fillPath(clip, qt_color(chip.color));
  }
  if (!flush) {
    painter.setPen(QPen(chip.selected ? theme_color(QColor(QStringLiteral("#D6924E")), this) : theme_color(QColor(QStringLiteral("#4A4C46")), this),
                        chip.selected ? 2.0 : 1.0));
    painter.setBrush(Qt::NoBrush); painter.drawPath(clip);
  }
  const int mark = large_ ? 11 : 8;
  // Flush palettes show the Global chain only on the hovered chip: on a palette of
  // Global swatches (every preset) a mark on each chip covers the colors.
  const bool show_link = !flush || index == hovered_;
  if (show_link && chip.source == SwatchChip::Source::swatch && chip.type == core::SwatchType::global) {
    const QRect corner(swatch.right() - mark, swatch.bottom() - mark, mark + 1, mark + 1);
    painter.fillRect(corner, QColor(0, 0, 0, 160));
    painter.drawPixmap(corner.adjusted(1, 1, -1, -1), ui_icon_pixmap(u"link", {mark - 1, mark - 1}, "#FFFFFF",
                                                                     devicePixelRatioF()));
  }
  if (chip.source == SwatchChip::Source::swatch && chip.type == core::SwatchType::spot) {
    const QPointF center(swatch.right() - mark / 2.0, swatch.bottom() - mark / 2.0);
    painter.setPen(QPen(QColor(0, 0, 0, 180), 1.0)); painter.setBrush(Qt::white);
    painter.drawEllipse(center, mark / 3.5, mark / 3.5);
  }
  if (chip.animated) {
    const double r = large_ ? 3.5 : 2.5;
    const QPointF c(swatch.left() + r + 2, swatch.top() + r + 2);
    QPainterPath diamond; diamond.moveTo(c.x(), c.y() - r); diamond.lineTo(c.x() + r, c.y());
    diamond.lineTo(c.x(), c.y() + r); diamond.lineTo(c.x() - r, c.y()); diamond.closeSubpath();
    painter.setPen(QPen(QColor(0, 0, 0, 180), 1.0)); painter.setBrush(QColor(QStringLiteral("#F2B233")));
    painter.drawPath(diamond);
  }
  if (chip.out_of_gamut) {
    QPainterPath corner; corner.moveTo(swatch.right() - mark + 1, swatch.top());
    corner.lineTo(swatch.right() + 1, swatch.top()); corner.lineTo(swatch.right() + 1, swatch.top() + mark - 1);
    corner.closeSubpath();
    painter.setPen(Qt::NoPen); painter.setBrush(QColor(QStringLiteral("#FFB34D"))); painter.drawPath(corner);
  }
  if (flush) {
    // No outline between flush chips: selection is an inset ring inside the chip, a
    // dark line under the accent so it reads on any swatch colour. Hover is drawn
    // outside the chip by paintFlushHover, over its neighbours.
    if (chip.selected) {
      const QRectF ring = QRectF(swatch).adjusted(1.5, 1.5, -1.5, -1.5);
      const qreal ring_radius = ui_corner_radius(2, this);
      painter.setBrush(Qt::NoBrush);
      painter.setPen(QPen(QColor(0, 0, 0, 150), 3.0));
      painter.drawRoundedRect(ring, ring_radius, ring_radius);
      painter.setPen(QPen(theme_color(QColor(QStringLiteral("#D6924E")), this), 2.0));
      painter.drawRoundedRect(ring, ring_radius, ring_radius);
    }
    painter.restore();
  }
  if (!list_) return;
  painter.setPen(theme_color(QColor(QStringLiteral("#D7DBD3")), this));
  const int text_left = swatch.right() + 8;
  // A resource chip (a library entry) has no colour value: its name takes the row.
  const QString value = chip.source == SwatchChip::Source::resource ? QString{}
      : chip.stops.size() >= 2 ? QStringLiteral("%1 stops").arg(chip.stops.size())
                               : QString::fromStdString(core::color_hex(chip.color));
  const QString uses = chip.source == SwatchChip::Source::swatch ? QString::number(chip.uses) : QString{};
  const auto metrics = painter.fontMetrics();
  const int uses_width = uses.isEmpty() ? 0 : metrics.horizontalAdvance(uses) + 8;
  const int value_width = metrics.horizontalAdvance(value) + 10;
  const QRect name_rect(text_left, rect.top(), std::max(0, rect.right() - text_left - value_width - uses_width), rect.height());
  painter.drawText(name_rect, Qt::AlignVCenter | Qt::AlignLeft,
                   metrics.elidedText(chip.name, Qt::ElideRight, name_rect.width()));
  painter.setPen(theme_color(QColor(QStringLiteral("#9A9D95")), this));
  painter.drawText(QRect(rect.right() - value_width - uses_width, rect.top(), value_width, rect.height()),
                   Qt::AlignVCenter | Qt::AlignRight, value);
  if (!uses.isEmpty())
    painter.drawText(QRect(rect.right() - uses_width, rect.top(), uses_width - 2, rect.height()),
                     Qt::AlignVCenter | Qt::AlignRight, uses);
}

QRect SwatchChipGrid::starRect(int index) const {
  const auto rect = chipRect(index);
  return {rect.right() - kStar - 3, rect.top() + 3, kStar, kStar};
}

// A gallery tile: the thumbnail (16:9), the star on it, the name and the detail line.
void SwatchChipGrid::paintTile(QPainter& painter, QRect rect, const SwatchChip& chip, bool hovered) const {
  const QRect image(rect.left(), rect.top(), rect.width(), rect.width() * 9 / 16);
  QPainterPath clip;
  const qreal tile_radius = ui_corner_radius(5, this);
  clip.addRoundedRect(QRectF(image).adjusted(0.5, 0.5, -0.5, -0.5), tile_radius, tile_radius);
  painter.fillPath(clip, theme_color(QColor(QStringLiteral("#26282B")), this));
  if (!chip.thumbnail.isNull()) {
    painter.save();
    painter.setClipPath(clip);
    painter.drawImage(image, chip.thumbnail);
    painter.restore();
  }
  const bool accent = chip.selected || hovered;
  painter.setPen(QPen(chip.selected ? theme_color(QColor(QStringLiteral("#D6924E")), this)
                                    : theme_color(QColor(hovered ? QStringLiteral("#AEB0AA")
                                                                 : QStringLiteral("#4A4C46")), this),
                      accent ? 2.0 : 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(clip);
  if (chip.starred) {
    const auto star = QRect(image.right() - kStar - 3, image.top() + 3, kStar, kStar);
    // The star sits on artwork: a dark disc keeps it legible on every thumbnail.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 120));
    painter.drawEllipse(QRectF(star).adjusted(-1, -1, 1, 1));
    command_search_star_icon(*chip.starred).paint(&painter, star);
  }
  const auto metrics = painter.fontMetrics();
  const QRect name(rect.left() + 2, image.bottom() + 4, rect.width() - 4, metrics.height());
  painter.setPen(theme_color(QColor(QStringLiteral("#D7DBD3")), this));
  painter.drawText(name, Qt::AlignLeft | Qt::AlignVCenter, metrics.elidedText(chip.name, Qt::ElideRight, name.width()));
  const QRect detail(name.left(), name.bottom() + 1, name.width(), metrics.height());
  painter.setPen(theme_color(QColor(QStringLiteral("#9A9D95")), this));
  painter.drawText(detail, Qt::AlignLeft | Qt::AlignVCenter,
                   metrics.elidedText(chip.detail, Qt::ElideRight, detail.width()));
}

void SwatchChipGrid::paintEvent(QPaintEvent* event) {
  QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
  // Only chips in the exposed area are drawn: a long library list scrolled into
  // view repaints just the rows that appeared.
  const QRect exposed = event->rect().adjusted(-2, -2, 2, 2);
  if (tile_columns_ > 0) {
    for (int i = 0; i < static_cast<int>(chips_.size()); ++i)
      if (chipRect(i).intersects(exposed))
        paintTile(painter, chipRect(i), chips_[static_cast<std::size_t>(i)], i == hovered_);
    return;
  }
  for (int i = 0; i < static_cast<int>(chips_.size()); ++i) {
    const auto rect = chipRect(i);
    if (!rect.intersects(exposed)) continue;
    if (list_ && (i == hovered_ || chips_[static_cast<std::size_t>(i)].selected))
      painter.fillRect(rect, theme_color(QColor(i == hovered_ ? QStringLiteral("#373B32") : QStringLiteral("#403B2E")), this));
    else if (i == hovered_ && !flushGrid()) {
      painter.setPen(QPen(theme_color(QColor(QStringLiteral("#AEB0AA")), this), 1.0)); painter.setBrush(Qt::NoBrush);
      painter.drawRoundedRect(QRectF(rect).adjusted(-1.5, -1.5, 1.5, 1.5),
                              ui_corner_radius(4, this), ui_corner_radius(4, this));
    }
    paintChip(painter, rect, chips_[static_cast<std::size_t>(i)], i);
  }
  // After every chip, so the ring lies over the neighbours instead of under them.
  if (flushGrid() && hovered_ >= 0 && hovered_ < static_cast<int>(chips_.size())) {
    // Outside the chip: a light ring with a dark edge on both sides reads on any
    // color. It only overlaps neighbours and the fixed margin, so nothing moves.
    const QRectF ring = QRectF(chipRect(hovered_)).adjusted(-1.0, -1.0, 1.0, 1.0);
    const qreal ring_radius = ui_corner_radius(3, this);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 170), 3.5));
    painter.drawRoundedRect(ring, ring_radius, ring_radius);
    painter.setPen(QPen(QColor(255, 255, 255, 235), 1.5));
    painter.drawRoundedRect(ring, ring_radius, ring_radius);
  }
  if (drop_index_ < 0) return;
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#D6924E")), this), 2.0)); painter.setBrush(Qt::NoBrush);
  if (drop_replace_) {
    const double grow = 1.0;
    painter.drawRoundedRect(QRectF(chipRect(drop_index_)).adjusted(-grow, -grow, grow, grow),
                            ui_corner_radius(4, this), ui_corner_radius(4, this));
    return;
  }
  const int count = static_cast<int>(chips_.size());
  const auto anchor = count == 0 ? QRect(margin(), margin(), chipSize(), chipSize())
      : chipRect(std::min(drop_index_, count - 1));
  if (list_) {
    const int y = drop_index_ >= count && count ? anchor.bottom() + 1 : anchor.top() - 1;
    painter.drawLine(anchor.left(), y, anchor.right(), y);
  } else {
    const int x = drop_index_ >= count && count ? anchor.right() + spacing() / 2 : anchor.left() - spacing() / 2;
    painter.drawLine(x, anchor.top(), x, anchor.bottom());
  }
}

void SwatchChipGrid::setHovered(int index) {
  if (index == hovered_) return;
  hovered_ = index;
  update();
  // SWATCH-003: spot swatches are display-only until print delivery exists.
  const auto* chip = index >= 0 && index < static_cast<int>(chips_.size()) ? &chips_[static_cast<std::size_t>(index)] : nullptr;
  setToolTip(!chip ? QString{} : chip->source == SwatchChip::Source::swatch && chip->type == core::SwatchType::spot
      ? chip->name + QStringLiteral(" · Spot (display-only: outputs as process color, no separations)")
      : chip->source == SwatchChip::Source::swatch && chip->type == core::SwatchType::global
      ? chip->name + QStringLiteral(" · Global (uses stay linked)")
      : chip->name);
  // A chip's detail line (its group in the Swatches grid) joins the tooltip outside tiles.
  if (chip && !chip->detail.isEmpty() && tile_columns_ == 0)
    setToolTip(toolTip() + QStringLiteral("\n") + chip->detail);
  if(chip && chip->source==SwatchChip::Source::material)
    bind_attribute_help(this,callbacks_.help.isEmpty()?QStringLiteral("surface_material.item"):callbacks_.help);
  if (chip && chip->source == SwatchChip::Source::resource && !callbacks_.help.isEmpty())
    bind_attribute_help(this, callbacks_.help);
  if (callbacks_.hovered) callbacks_.hovered(index);
}

void SwatchChipGrid::mousePressEvent(QMouseEvent* event) {
  pressed_ = event->button() == Qt::LeftButton ? indexAt(event->position().toPoint()) : -1;
  press_position_ = event->position().toPoint();
  QWidget::mousePressEvent(event);
}

void SwatchChipGrid::mouseMoveEvent(QMouseEvent* event) {
  const auto point = event->position().toPoint();
  if (event->buttons() == Qt::NoButton) { setHovered(indexAt(point)); return; }
  if (pressed_ < 0 || std::size_t(pressed_) >= chips_.size() || !event->buttons().testFlag(Qt::LeftButton) ||
      (point - press_position_).manhattanLength() < QApplication::startDragDistance()) return;
  const auto chip = chips_[static_cast<std::size_t>(pressed_)];

  const int dragged = pressed_;
  pressed_ = -1;
  if (chip.source == SwatchChip::Source::resource) {
    // A library resource: the grid's owner makes the payload (none: no drag).
    auto* payload = callbacks_.drag ? callbacks_.drag(dragged) : nullptr;
    if (!payload) return;
    QPointer<QDrag> drag = new QDrag(this);
    drag->setMimeData(payload);
    if (!chip.thumbnail.isNull()) drag->setPixmap(QPixmap::fromImage(chip.thumbnail).scaled(chipSize(), chipSize()));
    setHovered(-1);
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    if (drag) drag->deleteLater();
    return;
  }
  auto* mime = new QMimeData;
  // Swatch chips carry their id; Recent/Document chips carry a plain color.
  if (chip.source == SwatchChip::Source::material)
    mime->setData(kMaterialMime, QByteArray::fromStdString(chip.id.text()));
  else if (chip.source == SwatchChip::Source::swatch)
    mime->setData(QString::fromLatin1(kSwatchMimeType), QByteArray::fromStdString(chip.id.text()));
  else
    mime->setData(QString::fromLatin1(kSwatchColorMimeType), QByteArray::fromStdString(core::color_hex(chip.color)));
  mime->setText(QString::fromStdString(core::color_hex(chip.color)));
  QPixmap image(chipSize(), chipSize());
  image.fill(qt_color(chip.color));
  if (!chip.thumbnail.isNull()) image = QPixmap::fromImage(chip.thumbnail);
  QPointer<QDrag> drag = new QDrag(this);
  drag->setMimeData(mime);
  drag->setPixmap(image);
  setHovered(-1);
  // Assignment never moves the document Material. Qt owns pointer capture for
  // this nested drag loop; release its payload when the loop finishes, including
  // cancellation. The source may have been destroyed by the drop's refresh.
  if (chip.source == SwatchChip::Source::material)
    drag->exec(Qt::CopyAction, Qt::CopyAction);
  else
    drag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::MoveAction);
  if (drag) drag->deleteLater();
}

void SwatchChipGrid::mouseReleaseEvent(QMouseEvent* event) {
  const int index = indexAt(event->position().toPoint());
  // Qt sends no context-menu event inside popup windows (a grid in a gallery popup):
  // the right-button release opens the chip menu there instead.
  if (event->button() == Qt::RightButton && window()->windowType() == Qt::Popup && callbacks_.context) {
    setHovered(-1);
    callbacks_.context(index, event->globalPosition().toPoint());
    event->accept();
    return;
  }
  const bool star = tile_columns_ > 0 && index >= 0 && chips_[std::size_t(index)].starred &&
      starRect(index).contains(event->position().toPoint());
  if (event->button() == Qt::LeftButton && pressed_ >= 0 && index == pressed_ && star && callbacks_.starred)
    callbacks_.starred(index);
  else if (event->button() == Qt::LeftButton && pressed_ >= 0 && index == pressed_ && callbacks_.clicked)
    callbacks_.clicked(index, event->modifiers());
  pressed_ = -1;
  QWidget::mouseReleaseEvent(event);
}

void SwatchChipGrid::mouseDoubleClickEvent(QMouseEvent* event) {
  const int index = indexAt(event->position().toPoint());
  pressed_ = -1;
  if (event->button() == Qt::LeftButton && index >= 0 && callbacks_.activated) callbacks_.activated(index);
}

void SwatchChipGrid::leaveEvent(QEvent* event) { setHovered(-1); QWidget::leaveEvent(event); }

void SwatchChipGrid::contextMenuEvent(QContextMenuEvent* event) {
  const int index = indexAt(event->pos());
  setHovered(-1);
  if (callbacks_.context) callbacks_.context(index, event->globalPos());
  event->accept();
}

void SwatchChipGrid::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); updateGeometry(); }

void SwatchChipGrid::dragEnterEvent(QDragEnterEvent* event) {
  if (!accepts_swatches_ || !event->mimeData()->hasFormat(QString::fromLatin1(kSwatchMimeType))) return;
  event->acceptProposedAction();
}

void SwatchChipGrid::dragMoveEvent(QDragMoveEvent* event) {
  if (!accepts_swatches_ || !event->mimeData()->hasFormat(QString::fromLatin1(kSwatchMimeType))) {
    event->ignore(); return;
  }
  const auto [index, replace] = dropTarget(event->position().toPoint());
  const core::Uuid dragged{event->mimeData()->data(QString::fromLatin1(kSwatchMimeType)).toStdString()};
  const bool self = replace && chips_[static_cast<std::size_t>(index)].id == dragged;
  drop_index_ = self ? -1 : index; drop_replace_ = replace;
  update();
  if (self) event->ignore(); else event->acceptProposedAction();
}

void SwatchChipGrid::dragLeaveEvent(QDragLeaveEvent* event) {
  drop_index_ = -1; update(); QWidget::dragLeaveEvent(event);
}

void SwatchChipGrid::dropEvent(QDropEvent* event) {
  const auto [index, replace] = dropTarget(event->position().toPoint());
  drop_index_ = -1; update();
  if (!accepts_swatches_ || !event->mimeData()->hasFormat(QString::fromLatin1(kSwatchMimeType))) return;
  const core::Uuid dragged{event->mimeData()->data(QString::fromLatin1(kSwatchMimeType)).toStdString()};
  if (replace && chips_[static_cast<std::size_t>(index)].id == dragged) return;
  event->acceptProposedAction();
  // Deferred: the drop may rebuild this grid while Qt is still delivering it.
  if (callbacks_.dropped)
    QMetaObject::invokeMethod(this, [callback = callbacks_.dropped, dragged, index, replace] {
      callback(dragged, index, replace);
    }, Qt::QueuedConnection);
}

}  // namespace vecto::ui::windows
