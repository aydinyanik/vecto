#include "color_picker_widgets.hpp"
#include "ui_theme_colors.hpp"

// SWATCH-001 picker additions: the link header and the Swatches tab.

namespace vecto::ui::windows {

void ColorPickerPopover::setup_swatch_ui(QVBoxLayout& root, QHBoxLayout& modes, QHBoxLayout& body,
                                         QLayout* components) {
  swatch_header_ = new QWidget(this);
  swatch_header_->setObjectName(QStringLiteral("ColorPickerSwatchHeader"));
  auto* header = new QHBoxLayout(swatch_header_);
  header->setContentsMargins(0, 0, 0, 0); header->setSpacing(6);
  auto* chain = new QLabel(swatch_header_);
  chain->setPixmap(ui_icon_pixmap(u"link", {16, 16}, "#D6924E", devicePixelRatioF()));
  header->addWidget(chain);
  swatch_header_label_ = new QLabel(swatch_header_);
  swatch_header_label_->setObjectName(QStringLiteral("ColorPickerSwatchHeaderText"));
  swatch_header_label_->setStyleSheet(QStringLiteral("color:#D7D8D1;"));
  header->addWidget(swatch_header_label_, 1);
  swatch_unlink_ = new QToolButton(swatch_header_);
  swatch_unlink_->setObjectName(QStringLiteral("ColorPickerSwatchUnlink"));
  swatch_unlink_->setText(QStringLiteral("Make Unique"));
  swatch_unlink_->setIcon(ui_icon(u"unlink", {14, 14}, "#D7D8D1"));
  swatch_unlink_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  swatch_unlink_->setStyleSheet(QStringLiteral(
      "QToolButton{background:#171815;border:1px solid #34352F;border-radius:6px;color:#D7D8D1;padding:2px 8px;}"
      "QToolButton:hover{background:#2B2D28;border-color:#55584F;}"));
  connect(swatch_unlink_, &QToolButton::clicked, this, [this] {
    if (swatch_hooks_.unlink) swatch_hooks_.unlink();
    refreshSwatches();
  });
  header->addWidget(swatch_unlink_);
  swatch_header_->hide();
  root.insertWidget(0, swatch_header_);

  swatch_tab_ = new QToolButton(this);
  swatch_tab_->setObjectName(QStringLiteral("ColorPickerSwatchesTab"));
  swatch_tab_->setText(QStringLiteral("Swatches"));
  swatch_tab_->setAccessibleName(QStringLiteral("Document swatches"));
  swatch_tab_->setProperty("colorModelButton", true);
  swatch_tab_->setCheckable(true); swatch_tab_->setAutoExclusive(true);
  swatch_tab_->hide();
  modes.insertWidget(modes.indexOf(mode_buttons_.back()) + 1, swatch_tab_);
  connect(swatch_tab_, &QToolButton::clicked, this, [this] { show_swatch_page(true); refreshSwatches(); });
  for (auto* button : mode_buttons_)
    connect(button, &QToolButton::clicked, this, [this] { show_swatch_page(false); });

  swatch_stack_ = new QStackedWidget(this);
  auto* color_page = new QWidget(swatch_stack_);
  color_page->setLayout(components);
  components->setContentsMargins(0, 0, 0, 0);
  swatch_stack_->addWidget(color_page);
  swatch_list_ = new QListWidget(swatch_stack_);
  swatch_list_->setObjectName(QStringLiteral("ColorPickerSwatchList"));
  swatch_list_->setAccessibleName(QStringLiteral("Document swatches; click links a Global swatch, Alt-click copies"));
  swatch_list_->setViewMode(QListView::IconMode);
  swatch_list_->setMovement(QListView::Static);
  swatch_list_->setResizeMode(QListView::Adjust);
  swatch_list_->setIconSize({28, 28});
  swatch_list_->setGridSize({40, 40});
  swatch_list_->setFrameShape(QFrame::NoFrame);
  swatch_list_->setStyleSheet(QStringLiteral(
      "QListWidget{background:#171815;border:1px solid #34352F;border-radius:6px;outline:0;}"
      "QListWidget::item{border:1px solid transparent;border-radius:4px;}"
      "QListWidget::item:hover{border-color:#55584F;}"));
  connect(swatch_list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
    if (!item || !swatch_hooks_.apply) return;
    const bool copy = QApplication::keyboardModifiers().testFlag(Qt::AltModifier);
    swatch_hooks_.apply(item->data(Qt::UserRole).toString(), copy);
    refreshSwatches();
  });
  swatch_stack_->addWidget(swatch_list_);
  body.addWidget(swatch_stack_, 1);
}

void ColorPickerPopover::setSwatchHooks(SwatchHooks hooks) {
  swatch_hooks_ = std::move(hooks);
  if (active_) refreshSwatches();
}

void ColorPickerPopover::show_swatch_page(bool swatches) {
  if (!swatch_stack_) return;
  swatch_stack_->setCurrentIndex(swatches ? 1 : 0);
  if (swatches) { swatch_tab_->setChecked(true); return; }
  const auto name = application::color_model_name(model_);
  const auto text = QString::fromLatin1(name.data(), static_cast<int>(name.size()));
  for (auto* button : mode_buttons_) if (button->text() == text) button->setChecked(true);
}

void ColorPickerPopover::refreshSwatches() {
  using State = SwatchHeader::State;
  const auto header = swatch_hooks_.header ? swatch_hooks_.header() : SwatchHeader{};
  swatch_header_->setVisible(header.state != State::none);
  swatch_header_label_->setText(header.text);
  swatch_header_label_->setToolTip(header.tooltip);
  swatch_unlink_->setVisible(header.state == State::linked || header.state == State::mixed);
  swatch_unlink_->setToolTip(header.tooltip);
  const auto choices = swatch_hooks_.swatches ? swatch_hooks_.swatches() : std::vector<SwatchChoice>{};
  const bool available = static_cast<bool>(swatch_hooks_.swatches) && header.state != State::swatch;
  swatch_tab_->setVisible(available);
  if (!available && swatch_stack_->currentIndex() == 1) show_swatch_page(false);
  if (swatch_stack_->currentIndex() != 1) return;
  swatch_list_->clear();
  for (const auto& choice : choices) {
    QPixmap chip(28, 28);
    chip.fill(Qt::transparent);
    {
      QPainter painter(&chip);
      painter.setRenderHint(QPainter::Antialiasing);
      const qreal radius = ui_corner_radius(4, this);
      QPainterPath clip; clip.addRoundedRect(QRectF(1, 1, 26, 26), radius, radius);
      paint_checkerboard(painter, clip, QRect(1, 1, 26, 26), 6);
      painter.fillPath(clip, qt_color(choice.color));
      painter.setPen(QColor(QStringLiteral("#55584F"))); painter.drawPath(clip);
      if (choice.global) {
        const auto link = ui_icon_pixmap(u"link", {10, 10}, "#FFFFFF", 1.0);
        painter.fillRect(QRect(16, 16, 11, 11), QColor(0, 0, 0, 150));
        painter.drawPixmap(16, 16, link);
      }
    }
    auto* item = new QListWidgetItem(QIcon(chip), QString{}, swatch_list_);
    item->setData(Qt::UserRole, choice.id);
    item->setToolTip(choice.name + QStringLiteral(" · ") + QString::fromStdString(core::color_hex(choice.color)) +
        (choice.global ? QStringLiteral(" · Global: click links, Alt-click copies") : QStringLiteral(" · click copies")));
    item->setData(Qt::AccessibleTextRole, choice.name);
  }
}

}  // namespace vecto::ui::windows
