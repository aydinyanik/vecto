#include "rail_swatch_palette.hpp"
#include "attribute_help.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include "color_picker_support.hpp"
#include "flyout_tool_button.hpp"
#include "swatch_drop.hpp"
#include "swatches_panel.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QCursor>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include <memory>
#include <utility>

namespace vecto::ui::windows {

RailSwatchPalette::RailSwatchPalette(core::EditorServices& editor, SwatchesPanel& panel, QWidget* parent)
  : QToolButton(parent), editor_(editor), panel_(panel) {
  setObjectName(QStringLiteral("RailSwatchPalette"));
  set_icon_button(this, u"rail/swatches", QStringLiteral("Swatches · click to apply; drag a color sampler here"),
                  kToolRailIconSize, true);
  setAccessibleName(QStringLiteral("Swatches"));
  bind_attribute_help(this, QStringLiteral("RailSwatchPalette"), {}, QStringLiteral("Swatches"));
  leave_timer_.setInterval(120);
  connect(&leave_timer_, &QTimer::timeout, this, [this] { check_pointer(); });
  connect(this, &QToolButton::clicked, this, [this] { flyoutOpen() ? closeFlyout() : openFlyout(); });
  // The shared eyedropper gesture reports sampler drags here (no readback).
  auto& hooks = swatch_sampling_hooks();
  hooks.palette_track = [self = QPointer<RailSwatchPalette>(this)](QPoint global) -> std::optional<SwatchChip> {
    return self ? self->trackSample(global) : std::nullopt;
  };
  hooks.palette_end = [self = QPointer<RailSwatchPalette>(this)] { if (self) self->endSample(); };
}

RailSwatchPalette::~RailSwatchPalette() {
  auto& hooks = swatch_sampling_hooks();
  hooks.palette_track = {};
  hooks.palette_end = {};
  delete flyout_.data();
}

bool RailSwatchPalette::flyoutOpen() const noexcept { return flyout_ && flyout_->isVisible(); }

void RailSwatchPalette::openFlyout() {
  if (!flyout_) {
    const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    // Wayland positions top-level tool windows itself. Anchor a child overlay to
    // the shell, with a native layer so raise() also puts it above the canvas.
    auto* flyout = wayland ? new QFrame(window())
        : new QFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    if (wayland) {
      flyout->setAttribute(Qt::WA_DontCreateNativeAncestors);
      flyout->setAttribute(Qt::WA_NativeWindow);
    }
    flyout->setObjectName(QStringLiteral("RailSwatchFlyout"));
    flyout->setAttribute(Qt::WA_ShowWithoutActivating);
    flyout->setStyleSheet(QStringLiteral("#RailSwatchFlyout{background:#22251F;border:1px solid #3A3A3A;border-radius:7px;}"
                                         "QLabel{color:#9A9D95;}"));
    auto* layout = new QVBoxLayout(flyout);
    layout->setContentsMargins(8, 6, 8, 8); layout->setSpacing(4);
    recent_label_ = new QLabel(QStringLiteral("Recent Colors"), flyout);
    layout->addWidget(recent_label_);
    recent_grid_ = make_grid(flyout, QStringLiteral("RailSwatchRecentGrid"));
    layout->addWidget(recent_grid_);
    linked_label_ = new QLabel(QStringLiteral("Linked Colors"), flyout);
    layout->addWidget(linked_label_);
    grid_ = make_grid(flyout, QStringLiteral("RailSwatchFlyoutGrid"));
    layout->addWidget(grid_);
    flyout_ = flyout;
  }
  rebuild_chips();
  flyout_->adjustSize();
  // Opens beside the button, top-aligned with it.
  const auto global = mapToGlobal(QPoint(width() + 2, 0));
  flyout_->move(flyout_->parentWidget() ? flyout_->parentWidget()->mapFromGlobal(global) : global);
  flyout_->show();
  flyout_->raise();
  setDown(true);
  leave_timer_.start();
}

SwatchChipGrid* RailSwatchPalette::make_grid(QWidget* flyout, const QString& name) {
  // The callbacks need the grid they belong to; it is known only after construction.
  auto self = std::make_shared<SwatchChipGrid*>(nullptr);
  auto* grid = new SwatchChipGrid({
      .hovered = [this, self](int index) {
        if (sampling_ || !*self) return;  // Sampling previews through the sampler itself.
        const auto& chips = (*self)->chips();
        panel_.previewPaletteChip(index >= 0 && index < static_cast<int>(chips.size())
                                      ? &chips[static_cast<std::size_t>(index)] : nullptr);
      },
      .clicked = [this, self](int index, Qt::KeyboardModifiers modifiers) {
        if (!*self || index < 0 || index >= static_cast<int>((*self)->chips().size())) return;
        const auto chip = (*self)->chips()[static_cast<std::size_t>(index)];
        (void)panel_.applyPaletteChip(chip, modifiers.testFlag(Qt::AltModifier));
        rebuild_chips();
      }}, false, flyout);
  *self = grid;
  grid->setObjectName(name);
  grid->setFixedWidth(236);
  grid->setFlush(true);
  return grid;
}

void RailSwatchPalette::closeFlyout() {
  leave_timer_.stop();
  setDown(false);
  if (!flyout_ || !flyout_->isVisible()) return;
  for (auto* grid : {recent_grid_, grid_}) if (grid) grid->highlight(-1);
  if (!sampling_) panel_.previewPaletteChip(nullptr);
  flyout_->hide();
}

void RailSwatchPalette::rebuild_chips() {
  if (!grid_ || !recent_grid_) return;
  const std::pair<SwatchChipGrid*, QLabel*> sections[]{{recent_grid_, recent_label_}, {grid_, linked_label_}};
  recent_grid_->setChips(panel_.recentPaletteChips(), false, false);
  grid_->setChips(panel_.paletteChips(), false, false);
  // Empty sections are hidden; the flyout never shows category headers inside a list.
  for (const auto& [grid, label] : sections) {
    grid->setFixedHeight(grid->heightForWidth(grid->width()));
    grid->setVisible(!grid->chips().empty());
    label->setVisible(!grid->chips().empty());
  }
  if (flyout_) flyout_->adjustSize();
  update();
}

bool RailSwatchPalette::pointer_inside(QPoint global) const {
  if (QRect(mapToGlobal(QPoint(0, 0)), size()).adjusted(-2, -2, 4, 2).contains(global)) return true;
  return flyout_ && flyout_->isVisible() &&
      flyout_->rect().adjusted(-4, -4, 4, 4).contains(flyout_->mapFromGlobal(global));
}

void RailSwatchPalette::check_pointer() {
  if (!pointer_inside(vecto::ui::TabletInput::cursor_position())) closeFlyout();
}

std::optional<SwatchChip> RailSwatchPalette::trackSample(QPoint global) {
  sampling_ = true;
  if (!flyoutOpen()) {
    // Spring-loading: a sampler drag entering the button opens the flyout at once.
    if (!isVisible() || !QRect(mapToGlobal(QPoint(0, 0)), size()).contains(global)) return std::nullopt;
    openFlyout();
  }
  std::optional<SwatchChip> found;
  for (auto* grid : {recent_grid_, grid_}) {
    if (!grid) continue;
    const bool over = flyout_->rect().contains(flyout_->mapFromGlobal(global)) && grid->isVisible() &&
        grid->rect().contains(grid->mapFromGlobal(global));
    const int index = over ? grid->indexAt(grid->mapFromGlobal(global)) : -1;
    grid->highlight(index);
    if (index >= 0 && index < static_cast<int>(grid->chips().size()))
      found = grid->chips()[static_cast<std::size_t>(index)];
  }
  return found;
}

void RailSwatchPalette::endSample() {
  sampling_ = false;
  for (auto* grid : {recent_grid_, grid_}) if (grid) grid->highlight(-1);
  if (flyoutOpen()) rebuild_chips();  // Recent may have changed.
  check_pointer();
}

void RailSwatchPalette::enterEvent(QEnterEvent* event) {
  QToolButton::enterEvent(event);
  // Never open under a drag; a sampler drag spring-loads through trackSample().
  if (sampling_ || flyoutOpen() || !isEnabled() || vecto::ui::TabletInput::buttons() != Qt::NoButton) return;
  openFlyout();
}

void RailSwatchPalette::paintEvent(QPaintEvent* event) {
  QToolButton::paintEvent(event);
  QPainter painter(this);
  paint_flyout_indicator(painter, *this);
  // Current Recent color as a small corner chip.
  const auto& recent = editor_.session.document().swatches.swatches().recent;
  if (recent.empty()) return;
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF chip(width() - 13.0, height() - 13.0, 9.0, 9.0);
  const auto color = recent.front();
  const qreal radius = ui_corner_radius(2.0, this);
  QPainterPath clip; clip.addRoundedRect(chip, radius, radius);
  paint_checkerboard(painter, clip, chip.toAlignedRect(), 3);  // Shows through translucent colors.
  painter.setPen(QPen(QColor(QStringLiteral("#171815")), 1.0));
  painter.setBrush(qt_color(color));
  painter.drawPath(clip);
}

}  // namespace vecto::ui::windows
