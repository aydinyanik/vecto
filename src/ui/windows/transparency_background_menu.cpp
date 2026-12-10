#include "transparency_background_menu.hpp"

#include "attribute_help.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QPointer>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {

using Background = renderer::TransparencyBackground;

struct Choice {
  const char* label;
  const char* help_id;
  const char* object_name;
  Background value;
};

constexpr std::array<Choice, 4> kChoices{{
    {"Checkerboard Light", "canvas.transparent_background.checkerboard_light",
     "TransparencySwatchCheckerboardLight", Background::checkerboard_light},
    {"Checkerboard Dark", "canvas.transparent_background.checkerboard_dark",
     "TransparencySwatchCheckerboardDark", Background::checkerboard_dark},
    {"White", "canvas.transparent_background.white",
     "TransparencySwatchWhite", Background::white},
    {"Black", "canvas.transparent_background.black",
     "TransparencySwatchBlack", Background::black},
}};

QColor qcolor(core::Color color) {
  return QColor::fromRgbF(float(color.red), float(color.green), float(color.blue),
                          float(color.alpha));
}

// Paints the background it chooses, using the same checker colors as the canvas.
class TransparencySwatch final : public QAbstractButton {
 public:
  TransparencySwatch(Background value, bool current, QWidget* parent)
      : QAbstractButton(parent), value_(value) {
    setCheckable(true);
    setChecked(current);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  }

  QSize sizeHint() const override { return {36, 20}; }
  QSize minimumSizeHint() const override { return {24, 12}; }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF bounds = QRectF(rect()).adjusted(1, 0, -1, 0);
    const qreal radius = ui_corner_radius(3, this);
    QPainterPath shape;
    shape.addRoundedRect(bounds, radius, radius);
    paint_fill(painter, shape, bounds);
    // Borderless themes draw no rest or hover outline; the current choice keeps its ring.
    QPen outline(control_border_color(theme_color(QColor(0x48, 0x4A, 0x45), this), this), 1);
    if (isChecked()) {
      outline = QPen(palette().color(QPalette::Highlight), 2);
    } else if (underMouse()) {
      outline = QPen(control_border_color(palette().color(QPalette::WindowText), this), 1);
    }
    if (outline.color().alpha() == 0) return;
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    // Keep the stroke inside the swatch so every edge lines up with the search field.
    const qreal inset = outline.widthF() / 2.0;
    const qreal stroke_radius = std::max<qreal>(0, radius - inset);
    painter.drawRoundedRect(bounds.adjusted(inset, inset, -inset, -inset), stroke_radius, stroke_radius);
  }

 private:
  void paint_fill(QPainter& painter, const QPainterPath& shape, const QRectF& bounds) const {
    if (value_ == Background::white || value_ == Background::black) {
      painter.fillPath(shape, value_ == Background::white ? Qt::white : Qt::black);
      return;
    }
    const auto palette_colors = canvas_theme_palette();
    const auto& colors = value_ == Background::checkerboard_dark
        ? palette_colors.checker_dark : palette_colors.checker_light;
    painter.save();
    painter.setClipPath(shape);
    painter.fillRect(bounds, qcolor(colors[0]));
    constexpr int cell = 6;
    const QColor second = qcolor(colors[1]);
    for (int y = 0; y * cell < bounds.height(); ++y) {
      for (int x = 0; x * cell < bounds.width(); ++x) {
        if ((x + y) % 2 == 0) continue;
        painter.fillRect(QRectF(bounds.left() + x * cell, bounds.top() + y * cell, cell, cell),
                         second);
      }
    }
    painter.restore();
  }

  Background value_;
};

constexpr int kSearchGap = 3;

// QMenu sizes a widget row from its size hint. Before the menu shows, the row takes
// the height QMenu measured for its first text item, so it matches the other rows.
class SwatchRow final : public QWidget {
 public:
  SwatchRow(QMenu& menu, QWidget* parent) : QWidget(parent), menu_(&menu) {
    QObject::connect(&menu, &QMenu::aboutToShow, this, [this] { match_item_height(); });
  }

  QSize sizeHint() const override {
    // The extra top gap separates the swatches from the search field above.
    const int item = height_ > 0 ? height_ : fontMetrics().height() + 12;
    return {4 * 36, item + kSearchGap};
  }

 private:
  void match_item_height() {
    for (auto* action : menu_->actions()) {
      if (action->isSeparator() || !action->isVisible() || qobject_cast<QWidgetAction*>(action))
        continue;
      const int measured = menu_->actionGeometry(action).height();
      if (measured <= 0 || measured == height_) return;
      height_ = measured;
      updateGeometry();
      // FontChange makes QMenu measure its rows again, including this one.
      QEvent remeasure(QEvent::FontChange);
      QApplication::sendEvent(menu_, &remeasure);
      return;
    }
  }

  QMenu* menu_;
  int height_{};
};

}  // namespace

void populate_transparency_choices(QMenu& menu,renderer::TransparencyBackground current,
    QObject* receiver,std::function<void(renderer::TransparencyBackground)> changed) {
  for(const auto& choice:kChoices) {
    auto* action=menu.addAction(QString::fromLatin1(choice.label));action->setCheckable(true);action->setChecked(current==choice.value);
    QObject::connect(action,&QAction::triggered,receiver,[changed,value=choice.value]{changed(value);});
  }
}

void insert_transparency_swatch_row(QMenu& menu, QAction* before,
    renderer::TransparencyBackground current,
    std::function<void(renderer::TransparencyBackground)> changed) {
  auto* row = new SwatchRow(menu, &menu);
  row->setObjectName(QStringLiteral("TransparencySwatchRow"));
  // The application stylesheet fills plain widgets; the row shows the menu's own surface.
  row->setStyleSheet(QStringLiteral("QWidget#TransparencySwatchRow{background:transparent;}"));
  auto* layout = new QHBoxLayout(row);
  // The swatches share the row's full width with even gaps, so their outer edges
  // line up with the search field above them.
  layout->setContentsMargins(0, 2 + kSearchGap, 0, 2);
  layout->setSpacing(4);
  const QPointer<QMenu> guard(&menu);
  for (const auto& choice : kChoices) {
    auto* swatch = new TransparencySwatch(choice.value, current == choice.value, row);
    swatch->setObjectName(QString::fromLatin1(choice.object_name));
    swatch->setAccessibleName(QStringLiteral("Transparent Background: %1")
                                  .arg(QString::fromLatin1(choice.label)));
    bind_attribute_help(swatch, QString::fromLatin1(choice.help_id));
    layout->addWidget(swatch, 1);
    QObject::connect(swatch, &QAbstractButton::clicked, row,
                     [guard, changed, value = choice.value] {
                       changed(value);
                       if (guard) guard->close();
                     });
  }
  auto* action = new QWidgetAction(&menu);
  action->setDefaultWidget(row);
  menu.insertAction(before, action);
}

}  // namespace vecto::ui::windows
