#include "artboard_preset_widgets.hpp"

namespace vecto::ui::windows {

QString artboard_preset_theme() {
  return QStringLiteral(
      "QDialog#artboardPresetDialog{border:1px solid #3A3A3A;}"
      "#artboardPresetDialog QLabel{background:transparent;}"
      "#artboardPresetDialog QLabel#artboardPresetHeading{font-size:16px;color:#EEEEEE;}"
      "#artboardPresetDialog QLabel#artboardPresetName{font-size:16px;color:#EEEEEE;}"
      "#artboardPresetDialog QFrame[artboardDivider='true']{background:#383A36;border:0;}"
      "#artboardPresetDialog QListWidget{background:transparent;border:0;outline:0;}"
      "#artboardPresetDialog QListWidget::item{border:0;border-radius:6px;padding:6px 10px;}"
      "#artboardPresetDialog QListWidget::item:hover{background:#292B27;}"
      "#artboardPresetDialog QListWidget::item:selected{background:#3B3027;color:#E8A468;}"
      "#artboardPresetDialog QPushButton[artboardCard='true']{"
      "background:#191A18;border:1px solid #383A36;border-radius:6px;padding:0;}"
      "#artboardPresetDialog QPushButton[artboardCard='true']:hover{background:#252620;}"
      "#artboardPresetDialog QPushButton[artboardCard='true']:focus{background:#343631;}"
      "#artboardPresetDialog QPushButton[artboardCard='true']:checked{"
      "background:#342B20;}"
      "#artboardPresetDialog QLabel[artboardCardName='true']{color:#EEEEEE;}"
      "#artboardPresetDialog QLabel[artboardCardDimensions='true']{color:#A6A8A1;}"
      "#artboardPresetDialog QWidget[artboardThumbnail='true']{background:transparent;border:0;}"
      "#artboardPresetDialog QToolButton[artboardFavorite='true'],"
      "#artboardPresetDialog QToolButton[artboardFavorite='true']:hover,"
      "#artboardPresetDialog QToolButton[artboardFavorite='true']:focus,"
      "#artboardPresetDialog QToolButton[artboardFavorite='true']:pressed,"
      "#artboardPresetDialog QToolButton[artboardFavorite='true']:checked{"
      "background:transparent;border:0;border-radius:0;padding:0;min-height:0;min-width:0;}"
      "#artboardPresetDialog QToolButton[artboardGroup='true']{"
      "background:transparent;border:0;padding:6px 0;text-align:left;color:#C4C6BF;}"
      "#artboardPresetDialog QWidget#artboardResizeAnchor QToolButton{"
      "min-width:0;min-height:0;padding:0;border:1px solid #999999;border-radius:3px;background:#808080;}"
      "#artboardPresetDialog QWidget#artboardResizeAnchor QToolButton:hover,"
      "#artboardPresetDialog QWidget#artboardResizeAnchor QToolButton:focus{background:#B8BAB4;}"
      "#artboardPresetDialog QWidget#artboardResizeAnchor QToolButton:checked{"
      "background:#D48643;border-color:#D48643;}"
      "#artboardPresetDialog QPushButton#artboardPresetApply{background:#D48643;color:#191A18;border-color:#D48643;}"
      "#artboardPresetDialog QPushButton#artboardPresetApply:hover,"
      "#artboardPresetDialog QPushButton#artboardPresetApply:focus{background:#E09A5D;}"
      "#artboardPresetDialog QPushButton#artboardPresetApply:pressed{background:#A86E3C;}"
      "#artboardPresetDialog QPushButton#artboardPresetApply:disabled{background:#5F4A36;color:#92877A;border-color:#5F4A36;}");
}

ArtboardPresetThumbnail::ArtboardPresetThumbnail(double width, double height, QWidget* parent)
  : QWidget(parent), aspect_(width / height) {
  setProperty("artboardThumbnail", true);
  setFixedSize(42, 52);
  setAttribute(Qt::WA_TransparentForMouseEvents);
}

void ArtboardPresetThumbnail::paintEvent(QPaintEvent*) {
  const QSizeF page = aspect_ > 36.0 / 46 ? QSizeF(36, 36 / aspect_) : QSizeF(46 * aspect_, 46);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor("#B8BAB4"), 1.5));
  painter.setBrush(Qt::NoBrush);
  painter.drawRect(QRectF(QPointF((width() - page.width()) / 2, (height() - page.height()) / 2), page));
}

ArtboardPresetCard::ArtboardPresetCard(const ArtboardPreset& preset, bool favorite, QWidget* parent)
  : QPushButton(parent) {
  setProperty("artboardCard", true);
  setProperty("artboardPresetId", preset.id);
  setCheckable(true);
  setAutoDefault(false);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
  setAccessibleName(preset.name + QStringLiteral(", ") + artboard_preset_dimensions(preset));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(10, 6, 8, 6);
  row->setSpacing(10);
  row->addWidget(new ArtboardPresetThumbnail(preset.width, preset.height, this));
  auto* text = new QVBoxLayout;
  text->setSpacing(5);
  for (int i = 0; i < 2; ++i) {
    auto* label = new QLabel(i == 0 ? preset.name : artboard_preset_dimensions(preset), this);
    label->setProperty(i == 0 ? "artboardCardName" : "artboardCardDimensions", true);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    text->addWidget(label);
  }
  row->addLayout(text, 1);
  favorite_ = new QToolButton(this);
  favorite_->setProperty("artboardFavorite", true);
  favorite_->setCheckable(true);
  favorite_->setChecked(favorite);
  favorite_->setFixedSize(24, 24);
  set_icon_button(favorite_, u"star", QStringLiteral("Favorite ") + preset.name, {16, 16});
  row->addWidget(favorite_, 0, Qt::AlignVCenter);
}

QSize ArtboardPresetCard::sizeHint() const { return layout()->sizeHint().expandedTo({240, 64}); }

QSize ArtboardPresetCard::minimumSizeHint() const { return layout()->minimumSize().expandedTo({220, 64}); }

bool ArtboardPresetCard::hasHeightForWidth() const { return true; }

int ArtboardPresetCard::heightForWidth(int width) const { return std::max(64, layout()->totalHeightForWidth(width)); }

QToolButton* ArtboardPresetCard::favoriteButton() const { return favorite_; }

ArtboardPresetPreview::ArtboardPresetPreview(QWidget* parent)
  : QWidget(parent) {
  setMinimumHeight(180);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize ArtboardPresetPreview::sizeHint() const { return {280, 190}; }

void ArtboardPresetPreview::refresh(const core::ArtboardIntent& board) { board_ = board; update(); }

void ArtboardPresetPreview::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto& b = board_.settings.bleed;
  const double w = board_.width + b.left + b.right, h = board_.height + b.top + b.bottom;
  const double scale = std::min((width() - 48) / w, (height() - 24) / h);
  const QRectF full((width() - w * scale) / 2, (height() - h * scale) / 2, w * scale, h * scale);
  const QRectF trim(full.x() + b.left * scale, full.y() + b.top * scale,
                    board_.width * scale, board_.height * scale);
  painter.fillRect(full, QColor("#343633"));
  if (board_.transparent_background) {
    painter.save(); painter.setClipRect(trim);
    for (int y = 0; y < int(trim.height()) + 8; y += 8)
      for (int x = 0; x < int(trim.width()) + 8; x += 8)
        painter.fillRect(QRectF(trim.x() + x, trim.y() + y, 8, 8),
                         QColor((x / 8 + y / 8) % 2 ? "#777777" : "#aaaaaa"));
    painter.restore();
  } else {
    const auto c = core::color_in_space(board_.background, core::ColorSpace::srgb);
    painter.fillRect(trim, QColor(core::sdr_byte(c.red), core::sdr_byte(c.green),
                                  core::sdr_byte(c.blue), core::sdr_byte(c.alpha)));
  }
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QColor("#B8BAB4")); painter.drawRect(trim);
  if (b != core::PageEdges{}) {
    painter.setPen(QPen(QColor("#D48643"), 1, Qt::DashLine)); painter.drawRect(full);
  }
  const auto& m = board_.settings.margins;
  if (m != core::PageEdges{}) {
    painter.setPen(QPen(QColor("#728eaf"), 1, Qt::DashLine));
    painter.drawRect(trim.adjusted(m.left * scale, m.top * scale, -m.right * scale, -m.bottom * scale));
  }
}

}  // namespace vecto::ui::windows
