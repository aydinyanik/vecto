#include "color_mixer_presets.hpp"

#include "../windows/ui_theme_colors.hpp"
#include "vecto/application/color_mixer.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>

#include <algorithm>

namespace vecto_desktop {
namespace {
namespace app = vecto::application;
using vecto::ui::windows::theme_color;

// The mixer's 10:1 shape; images keep twice the pixels for high-density screens.
constexpr int kThumbnailWidth = 240, kThumbnailHeight = 24, kRowHeight = 32, kPad = 8, kGap = 12;

// A menu row drawn like a menu item: hover and keyboard highlight follow the menu's active action.
class PresetRow final : public QWidget {
 public:
  PresetRow(QMenu* menu, QWidgetAction* action, std::function<QImage()> image, QString name, bool current,
            int name_width)
      : QWidget(menu), menu_(menu), action_(action), image_(std::move(image)), name_(std::move(name)),
        current_(current), name_width_(name_width) {
    setFocusPolicy(Qt::NoFocus);  // the menu keeps the keys, so Return triggers the row
    setAccessibleName(name_);
    setFixedSize(kPad + name_width_ + kGap + kThumbnailWidth + kPad, kRowHeight);
    connect(menu, &QMenu::hovered, this, [this] { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (menu_->activeAction() == action_) {
      painter.setPen(Qt::NoPen);
      painter.setBrush(theme_color(QColor(QStringLiteral("#3B3126"))));
      const qreal radius = vecto::ui::windows::ui_corner_radius(4, this);
      painter.drawRoundedRect(QRectF(rect()), radius, radius);
    }
    auto font = this->font();
    font.setBold(current_);
    painter.setFont(font);
    painter.setPen(theme_color(QColor(QStringLiteral("#CCCCCC"))));
    painter.drawText(QRect(kPad, 0, name_width_, height()), Qt::AlignVCenter | Qt::AlignLeft, name_);
    const QRect thumbnail(width() - kPad - kThumbnailWidth, (height() - kThumbnailHeight) / 2, kThumbnailWidth,
                          kThumbnailHeight);
    if (const auto image = image_(); !image.isNull()) {
      painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
      painter.drawImage(QRectF(thumbnail), image);
    } else {
      painter.fillRect(thumbnail, theme_color(QColor(QStringLiteral("#15181B"))));
      QTimer::singleShot(100, this, [this] { update(); });
    }
  }
  void enterEvent(QEnterEvent*) override { menu_->setActiveAction(action_); }
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint())) return;
    // Close the menus first so they do not linger while the preset generates.
    while (auto* popup = QApplication::activePopupWidget()) popup->close();
    if (action_) action_->trigger();
  }

 private:
  QMenu* menu_;
  QPointer<QWidgetAction> action_;
  std::function<QImage()> image_;
  QString name_;
  bool current_;
  int name_width_;
};
}  // namespace

ColorMixerPresetThumbnails::~ColorMixerPresetThumbnails() {
  cancel_ = true;
  if (work_.valid()) work_.wait();
}

void ColorMixerPresetThumbnails::start() {
  if (work_.valid()) return;
  const auto& names = app::color_mixer_preset_names();
  paint_.resize(names.size());
  cel3_.resize(names.size());
  cel4_.resize(names.size());
  work_ = std::async(std::launch::async, [this, names] {
    std::vector<std::uint8_t> pixels;
    const auto store = [&](const app::ColorMixer& mixer, QImage& slot) {
      mixer.composite_rgba8(pixels, false);
      auto image = QImage(pixels.data(), app::kColorMixerWidth, app::kColorMixerHeight, app::kColorMixerWidth * 4,
                          QImage::Format_RGBA8888)
                       .scaled(kThumbnailWidth * 2, kThumbnailHeight * 2, Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
      const std::scoped_lock lock(mutex_);
      slot = std::move(image);
    };
    // Cel Shading rows are flat fills, so they come first; strokes need the mixer brush.
    for (std::size_t i = 0; i < names.size() && !cancel_; ++i)
      for (const int rows : {3, 4}) {
        app::ColorMixer mixer;
        mixer.view.rows = rows;
        app::generate_cel_shading(mixer, app::color_mixer_preset_colors(names[i]));
        store(mixer, rows == 3 ? cel3_[i] : cel4_[i]);
      }
    app::prepare_color_mixer();
    for (std::size_t i = 0; i < names.size() && !cancel_; ++i) {
      // Seed 1, as choosing the preset makes it.
      app::ColorMixer mixer;
      if (app::generate_color_mixer(mixer, names[i], 1)) store(mixer, paint_[i]);
    }
  });
}

QImage ColorMixerPresetThumbnails::image(std::size_t index, int cel_rows) const {
  const std::scoped_lock lock(mutex_);
  // Cel Shading uses at least 3 rows.
  const auto& images = cel_rows == 0 ? paint_ : cel_rows >= 4 ? cel4_ : cel3_;
  return index < images.size() ? images[index] : QImage{};
}

void add_color_mixer_presets(QMenu& menu, const ColorMixerPresetThumbnails& thumbnails, const std::string& current,
                             std::function<void(const std::string&)> choose, int cel_rows) {
  const auto& names = app::color_mixer_preset_names();
  auto bold = menu.font();
  bold.setBold(true);
  const QFontMetrics metrics(bold);
  int name_width = 0;
  for (const auto& name : names) name_width = std::max(name_width, metrics.horizontalAdvance(QString::fromStdString(name)));
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto name = QString::fromStdString(names[i]);
    auto* action = new QWidgetAction(&menu);
    action->setText(name);
    auto image = [&thumbnails, i, cel_rows] { return thumbnails.image(i, cel_rows); };
    action->setDefaultWidget(new PresetRow(&menu, action, std::move(image), name, names[i] == current, name_width));
    QObject::connect(action, &QAction::triggered, &menu, [choose, name = names[i]] { choose(name); });
    menu.addAction(action);
  }
}

}  // namespace vecto_desktop
