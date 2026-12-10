#include "xsheet_selection_bar.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QPainter>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QToolButton>
#include <algorithm>

namespace vecto::ui::windows {

XsheetSelectionBar::XsheetSelectionBar(core::EditorServices& editor, std::function<void(core::ActionResult)> command, QWidget* viewport)
    : QWidget(viewport) {
  setObjectName(QStringLiteral("xsheetSelectionBar"));
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(2, 2, 2, 2);
  grid->setSpacing(1);
  int count = 0;
  const auto add = [&](const char16_t* icon, const QString& tip, std::function<core::ActionResult()> action) {
    auto* button = new QToolButton(this);
    button->setAutoRaise(true);
    button->setFixedSize(25, 25);
    set_icon_button(button, icon, tip, {18, 18});
    connect(button, &QToolButton::clicked, this, [command, action] { command(action()); });
    grid->addWidget(button, count / 3, count % 3);
    ++count;
    return button;
  };
  add(u"fold-vertical", "Join touching holds of the same drawing", [&editor] { return editor.drawing_layers.join_selected_holds(); });
  add(u"eraser", "Make blank", [&editor] { return editor.drawing_layers.blank_selected_exposures(); });
  add(u"arrow-down-to-line", "Fill the gap after each cell", [&editor] { return editor.drawing_layers.fill_selected_gaps(); });
  add(u"arrow-down-up", "Reverse", [&editor] { return editor.timeline.mirror_selected_keys(); });
  add(u"iteration-ccw", "Ping-Pong", [&editor] { return editor.drawing_layers.ping_pong_timeline_selection(); });
  add(u"repeat-2", "Repeat once after the selection", [&editor] { return editor.drawing_layers.repeat_timeline_selection(1); });
  auto* tween = add(u"blend", attribute_tooltip(QStringLiteral("timeline.tween.create")),
                    [&editor] { return editor.drawing_layers.create_drawing_tweens(); });
  tween->setObjectName(QStringLiteral("xsheetCreateTween"));
  bind_attribute_help(tween, QStringLiteral("timeline.tween.create"));
  adjustSize();
  hide();
}

void XsheetSelectionBar::place(QRectF cells, int top) {
  if (cells.isEmpty()) {
    hide();
    return;
  }
  const int right = parentWidget()->width() - width();
  int x = int(cells.right()) + 3;
  if (x > right) x = int(cells.left()) - width() - 3;
  // Without room on either side, it overlaps the cells rather than leaving the view.
  x = std::clamp(x, 0, std::max(0, right));
  move(x, std::clamp(int(cells.top()), top, std::max(top, parentWidget()->height() - height())));
  show();
  raise();
}

void XsheetSelectionBar::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(neutral_theme_color(QColor(QStringLiteral("#3d4045"))));
  painter.setBrush(neutral_theme_color(QColor(QStringLiteral("#15191C"))));
  painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                          ui_corner_radius(4, this), ui_corner_radius(4, this));
}

}  // namespace vecto::ui::windows
