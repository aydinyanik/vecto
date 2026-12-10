#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtGui/QIconEngine>
#include <QtWidgets/QStyleOption>

#include <array>

namespace vecto::ui::windows {
namespace {

// Menu/action icons outlive a theme change. Render from their source tint, with
// a bounded one-pixmap cache, rather than keeping startup-colored pixmaps alive.
class ThemeIconEngine final : public QIconEngine {
 public:
  ThemeIconEngine(QString name, QSize size, QByteArray color, qreal dpr)
      : name_(std::move(name)), size_(size), color_(std::move(color)), dpr_(dpr) {}
  explicit ThemeIconEngine(QPixmap preview)
      : size_(preview.deviceIndependentSize().toSize()), dpr_(preview.devicePixelRatio()),
        preview_(std::move(preview)) {}

  QIconEngine* clone() const override { return new ThemeIconEngine(*this); }

  QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
    return preview_.isNull() ? size : size_.scaled(size, Qt::KeepAspectRatio);
  }

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
    const qreal dpr = painter->device()->devicePixelRatioF();
    QRect target(QPoint(), pixel_exact_icon_size(rect.size(), dpr));
    target.moveCenter(rect.center());
    painter->drawPixmap(target, render(target.size(), dpr, mode));
  }

  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State) override {
    return render(size.isEmpty() ? size_ : size, dpr_, mode);
  }

  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
    return render(size, scale, mode);
  }

  // Callers may supply an explicit glyph for one mode, such as dark icons on
  // an accent-colored selected row; other modes keep following the theme.
  void addPixmap(const QPixmap& pixmap, QIcon::Mode mode, QIcon::State) override {
    mode_pixmaps_[mode] = pixmap;
  }

 private:
  QPixmap render(QSize size, qreal dpr, QIcon::Mode mode) {
    if (const auto& explicit_pixmap = mode_pixmaps_[mode]; !explicit_pixmap.isNull()) {
      if (explicit_pixmap.size() == size * dpr) return explicit_pixmap;
      auto scaled = explicit_pixmap.scaled(size * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
      scaled.setDevicePixelRatio(dpr);
      return scaled;
    }
    // Folder colors are user-selected library labels, not interface chrome.
    const auto tint = name_ == QStringLiteral("folder-filled") ? color_ :
        theme_ink_color(QColor(QString::fromLatin1(color_))).name().toLatin1();
    if (cached_.isNull() || cached_size_ != size || cached_dpr_ != dpr ||
        cached_tint_ != tint || cached_mode_ != mode || cached_theme_ != ui_theme()) {
      if (preview_.isNull()) {
        cached_ = ui_icon_pixmap(name_, size, tint, dpr);
      } else {
        cached_ = preview_.scaled(size * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        cached_.setDevicePixelRatio(dpr);
        if (is_light_theme(ui_theme())) {
          QPainter painter(&cached_);
          painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
          painter.fillRect(cached_.rect(), Qt::black);
        }
      }
      if (mode == QIcon::Disabled) {
        // Platform styles may leave SVG icons almost unchanged when disabled.
        // Apply explicit opacity so disabled actions stay dim in every theme.
        QPainter painter(&cached_);
        painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        painter.fillRect(cached_.rect(), QColor(0, 0, 0, 90));
      }
      cached_size_ = size; cached_dpr_ = dpr; cached_tint_ = tint; cached_mode_ = mode;
      cached_theme_ = ui_theme();
    }
    return cached_;
  }

  QString name_;
  QSize size_, cached_size_;
  QByteArray color_, cached_tint_;
  qreal dpr_, cached_dpr_{};
  QIcon::Mode cached_mode_{QIcon::Normal};
  UiTheme cached_theme_{UiTheme::Dark};
  QPixmap cached_, preview_;
  std::array<QPixmap, 4> mode_pixmaps_;  // Indexed by QIcon::Mode.
};

}  // namespace

QIcon ui_icon(QStringView name, QSize size, QByteArray color, qreal dpr) {
  if (ui_icon_pixmap(name, size, color, dpr).isNull()) return {};
  return QIcon(new ThemeIconEngine(name.toString(), size, std::move(color), dpr));
}

QIcon ui_preview_icon(QPixmap source) {
  return source.isNull() ? QIcon{} : QIcon(new ThemeIconEngine(std::move(source)));
}

}  // namespace vecto::ui::windows
