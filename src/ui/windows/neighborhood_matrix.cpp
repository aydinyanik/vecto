#include "neighborhood_matrix.hpp"
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

NeighborhoodMatrixCell::NeighborhoodMatrixCell(std::size_t index, QWidget* parent)
  : QPushButton(parent), index_(index) {
  setObjectName(QStringLiteral("NeighborhoodCell%1").arg(index));
  setAccessibleName(QStringLiteral("Matrix sample X %1, Y %2%3")
      .arg(int(index % 9) - 4).arg(int(index / 9) - 4)
      .arg(index == core::kNeighborhoodCenter ? QStringLiteral(", center pixel") : QString{}));
  setFocusPolicy(Qt::StrongFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(24, 24);
  setToolTip(QStringLiteral("Click and type, or drag to adjust. Ctrl-click selects cells; Shift-click selects a rectangle. Alt-click keys this cell."));
}

QSize NeighborhoodMatrixCell::sizeHint() const { return {32, 32}; }

void NeighborhoodMatrixCell::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto box = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
  painter.setPen(QColor(selected ? "#99724F" : "#45413B"));
  painter.setBrush(QColor(selected ? "#514133" : "#292724"));
  painter.drawRoundedRect(box, ui_corner_radius(2, this), ui_corner_radius(2, this));
  if (mask && mixed) paint_mixed_checkbox_stripes(painter, rect().adjusted(6, 6, -6, -6));
  else {
    painter.setPen(isEnabled() ? QColor("#DED9D0") : QColor("#77736C"));
    const QString text = mixed ? QString(QChar(0x2014)) : mask
        ? (enabled_sample ? QString(QChar(0x2713)) : QString(QChar(0x00B7)))
        : QString::number(weight, 'g', width() < 40 ? 3 : 5);
    auto font = painter.font(); if (width() < 40) font.setPointSizeF(8); painter.setFont(font);
    painter.drawText(rect().adjusted(2, 1, -2, -3), Qt::AlignCenter,
        painter.fontMetrics().elidedText(text, Qt::ElideRight, width() - 4));
  }
  if (index_ == core::kNeighborhoodCenter) {
    painter.setPen(Qt::NoPen); painter.setBrush(QColor("#BC9A76"));
    painter.drawEllipse(QPointF(width() - 5., height() - 5.), 2, 2);
  }
}

NeighborhoodMatrix::NeighborhoodMatrix(QWidget* parent)
  : QWidget(parent), grid_(new QGridLayout(this)) {
  setObjectName(QStringLiteral("NeighborhoodMatrix"));
  grid_->setContentsMargins(0, 0, 0, 0); grid_->setSpacing(2);
  setMinimumSize(216, 216); setMaximumHeight(330);
  for (std::size_t i = 0; i < cells.size(); ++i) cells[i] = new NeighborhoodMatrixCell(i, this);
  setSize(core::NeighborhoodSize::three);
}

void NeighborhoodMatrix::setSize(core::NeighborhoodSize size) {
  if (size_ && *size_ == size) return;
  size_ = size;
  for (auto* cell : cells) { grid_->removeWidget(cell); cell->hide(); }
  for (int i = 0; i < 9; ++i) { grid_->setColumnStretch(i, 0); grid_->setRowStretch(i, 0); }
  const int radius = core::neighborhood_width(size) / 2;
  for (int y = -radius; y <= radius; ++y) for (int x = -radius; x <= radius; ++x) {
    auto* cell = cells[core::neighborhood_cell(x, y)];
    grid_->addWidget(cell, y + radius, x + radius); cell->show();
    grid_->setColumnStretch(x + radius, 1); grid_->setRowStretch(y + radius, 1);
  }
}

std::optional<std::size_t> NeighborhoodMatrix::cellAt(QPoint global) const {
  for (std::size_t i = 0; i < cells.size(); ++i)
    if (!cells[i]->isHidden() && cells[i]->rect().contains(cells[i]->mapFromGlobal(global))) return i;
  return std::nullopt;
}

}  // namespace vecto::ui::windows
