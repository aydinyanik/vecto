#include "theme_preview.hpp"
#include "ui_theme.hpp"
#include "attribute_tooltips.hpp"
#include "../numeric_field.hpp"
#include <QtGui/QMouseEvent>
#include <QtGui/QHelpEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QRadioButton>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <vector>

namespace vecto::ui::windows {
namespace {
QString role_tooltip(ThemeColorRole role) {
  if (role == ThemeColorRole::Gutter) return attribute_tooltip(QStringLiteral("interface.theme.gutter"));
  const auto& entry = theme_color_roles[static_cast<std::size_t>(role)];
  return QStringLiteral("%1 · %2").arg(QLatin1String(entry.group), QLatin1String(entry.name));
}
}  // namespace

class ThemeWorkspacePreview final : public QWidget {
 public:
  explicit ThemeWorkspacePreview(QWidget* parent) : QWidget(parent) {
    setMinimumSize(260, 150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAccessibleName(QStringLiteral("Miniature workspace. Select a color role below or click a component."));
  }
  UiThemePalette colors;
  ThemeColorRole selected{ThemeColorRole::Surface};
  std::function<void(ThemeColorRole)> picked;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(workspace_transform());
    hits_.clear();
    const auto box = [&](QRectF rect, ThemeColorRole role, double radius = 0.) {
      painter.setPen(Qt::NoPen); painter.setBrush(colors.color(role));
      const qreal rounded = ui_corner_radius(radius, this);
      painter.drawRoundedRect(rect, rounded, rounded);
      hits_.push_back({rect, role});
    };
    const auto text = [&](QRectF rect, const QString& value, ThemeColorRole role = ThemeColorRole::Text) {
      painter.setPen(colors.color(role)); painter.drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, value);
      hits_.push_back({rect, role});
    };
    auto font = painter.font(); font.setPixelSize(10); painter.setFont(font);
    box({0, 0, 520, 260}, ThemeColorRole::Gutter, 6);
    box({1, 1, 518, 29}, ThemeColorRole::Raised, 5);
    text({10, 3, 170, 24}, QStringLiteral("Vecto   File   Edit   View"));
    box({385, 7, 124, 16}, ThemeColorRole::Input, 4);
    text({393, 7, 110, 16}, QStringLiteral("Search commands"), ThemeColorRole::SecondaryText);
    box({1, 32, 30, 173}, ThemeColorRole::Input);
    for (int i = 0; i < 5; ++i) {
      box({6, 38. + i * 29, 20, 21}, i == 0 ? ThemeColorRole::Selection : ThemeColorRole::Raised, 4);
      text({11, 38. + i * 29, 13, 21}, QString::number(i + 1));
    }
    box({34, 32, 303, 173}, ThemeColorRole::Workspace);
    box({42, 40, 30, 22}, ThemeColorRole::WorkspaceAlternate, 4);
    text({48, 40, 25, 22}, QStringLiteral("2D"));
    // Fixed artwork colors make clear that a theme affects editor chrome only.
    painter.setPen(colors.color(ThemeColorRole::Outline)); painter.setBrush(QColor("#F8F5EF"));
    painter.drawRect(QRectF(97, 59, 182, 114));
    hits_.push_back({{94, 56, 188, 120}, ThemeColorRole::Outline});
    painter.setPen(Qt::NoPen); painter.setBrush(QColor("#E28B53")); painter.drawEllipse(QRectF(135, 79, 67, 67));
    painter.setBrush(QColor("#527C9C")); painter.drawRoundedRect(QRectF(183, 107, 58, 42), 9, 9);
    painter.setPen(QPen(colors.color(ThemeColorRole::Accent), 1.5)); painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(131, 75, 75, 75));
    hits_.push_back({{128, 72, 81, 81}, ThemeColorRole::Accent});
    for (int grid = 0; grid < 2; ++grid)
      for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 4; ++x)
          box({43. + x * 8 + grid * 43, 181. + y * 8, 8, 8},
              static_cast<ThemeColorRole>((grid ? 20 : 18) + (x + y) % 2));
    box({340, 32, 179, 86}, ThemeColorRole::Input);
    text({350, 35, 150, 18}, QStringLiteral("Objects"), ThemeColorRole::SecondaryText);
    box({345, 57, 168, 23}, ThemeColorRole::Selection, 3);
    text({355, 57, 155, 23}, QStringLiteral("▾  Group   /   Circle"), ThemeColorRole::BrightText);
    box({345, 84, 168, 24}, ThemeColorRole::SelectionHover, 3);
    text({367, 84, 140, 24}, QStringLiteral("Rectangle"));
    box({340, 121, 179, 84}, ThemeColorRole::Surface);
    text({350, 123, 150, 20}, QStringLiteral("Transform"), ThemeColorRole::SecondaryText);
    box({348, 148, 76, 23}, ThemeColorRole::Input, 4);
    box({431, 148, 76, 23}, ThemeColorRole::Input, 4);
    text({355, 148, 64, 23}, QStringLiteral("X     120")); text({438, 148, 64, 23}, QStringLiteral("Y      80"));
    text({350, 175, 156, 20}, QStringLiteral("Disabled property"), ThemeColorRole::Muted);
    box({1, 208, 518, 51}, ThemeColorRole::Input);
    text({10, 210, 90, 20}, QStringLiteral("Timeline"), ThemeColorRole::SecondaryText);
    box({102, 233, 400, 13}, ThemeColorRole::Raised, 3);
    box({102, 233, 144, 13}, ThemeColorRole::Selection, 3);
    box({240, 210, 2, 43}, ThemeColorRole::Accent);
    box({510, 37, 5, 75}, ThemeColorRole::Rail, 2);
    box({510, 42, 5, 22}, ThemeColorRole::Muted, 2);
    painter.setBrush(Qt::NoBrush);
    for (const auto& hit : hits_) if (hit.role == selected) {
      painter.setPen(QPen(colors.color(ThemeColorRole::Text), 1, Qt::DashLine));
      painter.drawRect(hit.rect.adjusted(1, 1, -1, -1));
    }
  }
  void mousePressEvent(QMouseEvent* event) override {
    const auto point = workspace_transform().inverted().map(event->position());
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
      if (it->rect.contains(point)) { if (picked) picked(it->role); break; }
  }
  bool event(QEvent* event) override {
    if (event->type() == QEvent::ToolTip) {
      const auto* help = static_cast<QHelpEvent*>(event);
      const auto point = workspace_transform().inverted().map(QPointF(help->pos()));
      for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) if (it->rect.contains(point)) {
        QToolTip::showText(help->globalPos(), role_tooltip(it->role), this); return true;
      }
      QToolTip::hideText(); return true;
    }
    return QWidget::event(event);
  }
 private:
  QTransform workspace_transform() const {
    const auto scale = std::min(width() / 520.0, height() / 260.0);
    QTransform transform;
    transform.translate((width() - 520 * scale) / 2, (height() - 260 * scale) / 2);
    transform.scale(scale, scale);
    return transform;
  }
  struct Hit { QRectF rect; ThemeColorRole role; };
  std::vector<Hit> hits_;
};

ThemePreview::ThemePreview(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("ThemePreview"));
  setAttribute(Qt::WA_StyledBackground);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(6, 0, 0, 0); layout->setSpacing(8);
  workspace_ = new ThemeWorkspacePreview(this); layout->addWidget(workspace_, 1);
  workspace_->picked = [this](ThemeColorRole role) { if (roleSelected) roleSelected(role); };
  auto* tabs = new QTabWidget(this); tabs->setObjectName(QStringLiteral("ThemePreviewTabs"));
  auto* controls = new QWidget(tabs); auto* grid = new QGridLayout(controls);
  auto* normal = new QPushButton(QStringLiteral("Button"), controls);
  auto* checked = new QPushButton(QStringLiteral("Selected"), controls); checked->setCheckable(true); checked->setChecked(true);
  auto* disabled = new QPushButton(QStringLiteral("Disabled"), controls); disabled->setEnabled(false);
  for (auto* button : {normal, checked, disabled}) button->setAutoDefault(false);
  grid->addWidget(normal, 0, 0); grid->addWidget(checked, 0, 1); grid->addWidget(disabled, 0, 2);
  sample(*normal, ThemeColorRole::Raised); sample(*checked, ThemeColorRole::Selection); sample(*disabled, ThemeColorRole::Muted);
  auto* combo = new QComboBox(controls); combo->addItems({QStringLiteral("Dropdown"), QStringLiteral("Another option")});
  combo->setObjectName(QStringLiteral("ThemePreviewDropdown")); grid->addWidget(combo, 1, 0); sample(*combo, ThemeColorRole::Input);
  auto* number = new NumericField(QStringLiteral("X"), 24, controls);
  number->editor()->setRange(-1000, 1000); number->editor()->setValue(24);
  grid->addWidget(number, 1, 1); sample(*number->editor(), ThemeColorRole::Input);
  auto* field = new QLineEdit(controls); field->setPlaceholderText(QStringLiteral("Focus / type here"));
  field->setObjectName(QStringLiteral("ThemePreviewText")); grid->addWidget(field, 1, 2); sample(*field, ThemeColorRole::Text);
  auto* check = new QCheckBox(QStringLiteral("Checkbox"), controls); check->setChecked(true);
  auto* radio = new QRadioButton(QStringLiteral("Radio"), controls); radio->setChecked(true);
  radio->setObjectName(QStringLiteral("ThemePreviewRadio")); check->setObjectName(QStringLiteral("ThemePreviewCheckbox"));
  grid->addWidget(check, 2, 0); grid->addWidget(radio, 2, 1);
  sample(*check, ThemeColorRole::Accent); sample(*radio, ThemeColorRole::Accent);
  auto* menu_button = new QPushButton(QStringLiteral("Menu"), controls); menu_button->setAutoDefault(false);
  auto* menu = new QMenu(menu_button); menu->addAction(QStringLiteral("Normal item"));
  auto* action = menu->addAction(QStringLiteral("Checked item")); action->setCheckable(true); action->setChecked(true);
  menu->addSeparator(); menu->addAction(QStringLiteral("Disabled item"))->setEnabled(false);
  menu_button->setMenu(menu); grid->addWidget(menu_button, 2, 2); sample(*menu_button, ThemeColorRole::Raised);
  auto* progress = new QProgressBar(controls); progress->setRange(0, 100); progress->setValue(62);
  grid->addWidget(progress, 3, 0, 1, 3); sample(*progress, ThemeColorRole::Accent);
  tabs->addTab(controls, QStringLiteral("Widget samples"));
  auto* tree = new QTreeWidget(tabs); tree->setHeaderLabels({QStringLiteral("Hierarchy"), QStringLiteral("State")});
  tree->setAlternatingRowColors(true); tree->setMinimumHeight(145);
  for (int i = 0; i < 18; ++i) {
    auto* item = new QTreeWidgetItem(tree, {QStringLiteral("Object %1").arg(i + 1), i == 2 ? QStringLiteral("Disabled") : QStringLiteral("Visible")});
    if (i == 1) tree->setCurrentItem(item);
    if (i == 2) item->setDisabled(true);
  }
  tabs->addTab(tree, QStringLiteral("Tree / scrollbars")); sample(*tree->viewport(), ThemeColorRole::Selection);
  tabs->addTab(new QLabel(QStringLiteral("A disabled tab"), tabs), QStringLiteral("Disabled")); tabs->setTabEnabled(2, false);
  layout->addWidget(tabs); sample(*tabs, ThemeColorRole::Surface);
}

void ThemePreview::sample(QWidget& widget, ThemeColorRole role) {
  widget.setProperty("_vectoSampleRole", static_cast<int>(role)); widget.installEventFilter(this);
  widget.setToolTip(role_tooltip(role));
}
bool ThemePreview::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::MouseButtonPress && roleSelected)
    roleSelected(static_cast<ThemeColorRole>(watched->property("_vectoSampleRole").toInt()));
  return QWidget::eventFilter(watched, event);
}
void ThemePreview::setTheme(UiTheme theme, const UiThemePalette& palette) {
  workspace_->colors = palette; workspace_->update(); set_theme_preview(*this, theme, palette);
}
void ThemePreview::setRole(ThemeColorRole role) {
  workspace_->selected = role; workspace_->update();
}
}  // namespace vecto::ui::windows
