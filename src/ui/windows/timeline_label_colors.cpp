#include "timeline_label_colors.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QWidgetAction>
#include <cmath>
#include <string>
#include <unordered_map>
#include <utility>

namespace vecto::ui::windows {
namespace {
// Label hues run from 55° round to 10°, leaving out the oranges around the key color (31°).
constexpr int kFirstLabelHue = 55, kLabelHueSpan = 315;
const QString kObjectColorsGroup = QStringLiteral("timeline/objectColors");

// Saved label colors, read once: timeline rebuilds look up every row's owner.
// add_label_color_swatches is the only writer and updates this copy too.
std::unordered_map<std::string, QColor>& saved_object_colors() {
  static auto colors = [] {
    std::unordered_map<std::string, QColor> result;
    QSettings settings;
    settings.beginGroup(kObjectColorsGroup);
    for (const auto& key : settings.childKeys())
      if (const QColor color(settings.value(key).toString()); color.isValid()) result.emplace(key.toStdString(), color);
    return result;
  }();
  return colors;
}
}  // namespace

QColor timeline_object_color(const core::Uuid& owner) {
  const auto& saved = saved_object_colors();
  if (const auto found = saved.find(owner.text()); found != saved.end()) return found->second;
  std::uint32_t hash = 2166136261u;
  for (const unsigned char byte : owner.text()) hash = (hash ^ byte) * 16777619u;
  return QColor::fromHsl(static_cast<int>((kFirstLabelHue + hash % kLabelHueSpan) % 360), 74, 133);
}

void add_label_color_swatches(QMenu& menu, std::vector<core::Uuid> targets, std::function<void(QColor)> changed) {
  auto* action = new QWidgetAction(&menu);
  auto* palette = new QWidget(&menu);
  palette->setAutoFillBackground(true);
  auto colors = palette->palette();
  colors.setColor(QPalette::Window, neutral_theme_color(QColor(QStringLiteral("#242424"))));
  palette->setPalette(colors);
  auto* grid = new QGridLayout(palette);
  grid->setContentsMargins(6, 6, 6, 6);
  grid->setSpacing(2);
  for (int i = 0; i < kTimelineLabelColorCount; ++i) {
    const QColor color = timeline_label_color(i);
    auto* button = new QPushButton(palette);
    button->setObjectName(QStringLiteral("timelineLabelColor%1").arg(i));
    button->setAccessibleName(QStringLiteral("Label color %1 (%2)").arg(i + 1).arg(color.name()));
    button->setToolTip(button->accessibleName());
    button->setFixedSize(30, 30);
    button->setIconSize(QSize(20, 20));
    QPixmap swatch(20, 20);
    swatch.fill(color);
    button->setIcon(QIcon(swatch));
    grid->addWidget(button, i / 5, i % 5);
    QObject::connect(button, &QPushButton::clicked, &menu, [&menu, targets, color, changed] {
      QSettings settings;
      for (const auto& target : targets) {
        settings.setValue(kObjectColorsGroup + QLatin1Char('/') + QString::fromStdString(target.text()), color.name());
        saved_object_colors().insert_or_assign(target.text(), color);
      }
      changed(color);
      menu.close();
    });
  }
  action->setDefaultWidget(palette);
  menu.addAction(action);
}

QColor timeline_label_color(int index) {
  return QColor::fromHsl(int(std::lround(kFirstLabelHue + index * double(kLabelHueSpan) / (kTimelineLabelColorCount - 1))) % 360, 74, 133);
}


void exec_label_color_menu(QWidget* parent, QPoint global, std::vector<core::Uuid> targets, std::function<void(QColor)> changed) {
  QMenu menu(parent);
  add_label_color_swatches(menu, std::move(targets), std::move(changed));
  // Arrow keys and Enter reach the swatches once the menu is up.
  QTimer::singleShot(0, &menu, [&menu] {
    if (auto* first = menu.findChild<QPushButton*>()) first->setFocus(Qt::PopupFocusReason);
  });
  menu.exec(global);
}

}  // namespace vecto::ui::windows
