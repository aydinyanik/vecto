#include "canvas_channel_picker.hpp"

#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../system_cursor.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QFontMetrics>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QMenu>

#include <algorithm>

namespace vecto::ui::windows {

namespace {
// The mode switch's measurements: 10 px text inset, 8 px gap before the 14 px chevron.
constexpr int kTextInset = 10;
constexpr int kChevronGap = 8;
constexpr int kChevronSize = 14;
constexpr int kHeight = 28;
const QString kHelp = QStringLiteral("NodeGraphImageChannelPicker");
}  // namespace

std::vector<CanvasChannelChoice> canvas_channel_choices(const core::Document& document, const core::Uuid& object) {
  std::vector<CanvasChannelChoice> result;
  const auto outputs = core::object_image_outputs(document, object);
  if (outputs.empty()) return result;
  for (const auto& output : outputs)
    result.push_back({QString::fromStdString(output.name), {output.main ? std::string{} : output.name, {}}, output.main,
                      output.interpretation == core::ImageOutputInterpretation::data});
  const auto* owner = document.object_of(object);
  std::vector<const core::NodeGraphTag*> viewers;
  for (const auto& graph : owner->node_graphs)
    if (core::connected_graph_viewer(document, object, graph.id)) viewers.push_back(&graph);
  for (const auto* graph : viewers) {
    const auto label = viewers.size() > 1 ? QStringLiteral("Viewer · ") + QString::fromStdString(graph->name)
                                          : QStringLiteral("Viewer");
    result.push_back({label, {{}, graph->id}, false, false});
  }
  return result;
}

CanvasChannelPicker::CanvasChannelPicker(core::EditorServices& editor, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("canvasChannelPicker"));
  setAccessibleName(QStringLiteral("Channel Picker"));
  setFocusPolicy(Qt::StrongFocus);
  setCursor(system_cursor(Qt::PointingHandCursor));
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("canvasChannelPickerMenu"));
  menu_->setToolTipsVisible(true);
  bind_attribute_help(this, kHelp);
  hide();
}

bool CanvasChannelPicker::set_object(const std::optional<core::Uuid>& object) {
  auto choices = object ? canvas_channel_choices(editor_.session.displayed_document(), *object)
                        : std::vector<CanvasChannelChoice>{};
  const bool same = object_ == object.value_or(core::Uuid{}) && choices.size() == choices_.size() &&
      std::ranges::equal(choices, choices_, [](const auto& a, const auto& b) {
        return a.label == b.label && a.view == b.view && a.main == b.main && a.data == b.data;
      });
  object_ = object.value_or(core::Uuid{});
  if (!same) {
    choices_ = std::move(choices);
    menu_->hide();
  }
  update_layout();
  update();
  return choices_.size() >= 2;
}

std::size_t CanvasChannelPicker::current() const {
  const auto view = editor_.evaluation.graph_channel(object_);
  const auto found = std::ranges::find(choices_, view, &CanvasChannelChoice::view);
  return found == choices_.end() ? 0 : static_cast<std::size_t>(found - choices_.begin());
}

QString CanvasChannelPicker::current_label() const {
  return choices_.empty() ? QString() : choices_[current()].label;
}

void CanvasChannelPicker::choose(const core::GraphChannelView& view) {
  if (object_.empty()) return;
  (void)editor_.evaluation.set_graph_channel(object_, view);
  update_layout();
  update();
  if (changed_) changed_();
}

QFont CanvasChannelPicker::label_font() const {
  QFont value = font();
  value.setWeight(QFont::Normal);
  value.setPixelSize(12);
  return value;
}

void CanvasChannelPicker::update_layout() {
  const QFontMetrics metrics(label_font(), this);
  setFixedSize(kTextInset + metrics.horizontalAdvance(current_label()) + kChevronGap + kChevronSize + kTextInset, kHeight);
}

void CanvasChannelPicker::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange ||
      event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
    update_layout();
}

void CanvasChannelPicker::paintEvent(QPaintEvent*) {
  // The mode switch's chrome: a dark base, the shared highlight on the active segment (here
  // the one segment) and the theme's control outline.
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QPainterPath outline;
  outline.addRoundedRect(frame, ui_corner_radius(7, this), ui_corner_radius(7, this));
  painter.fillPath(outline, neutral_theme_color(QColor("#191A18"), this));
  const bool other = !choices_.empty() && current() != 0;
  if (other) painter.fillPath(outline, palette().color(QPalette::Highlight));
  painter.setPen(QPen(control_border_color(neutral_theme_color(QColor("#3A3A3A"), this), this), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(outline);
  painter.setFont(label_font());
  // Highlighted while the canvas shows something other than the render (Main).
  painter.setPen(other ? palette().color(QPalette::HighlightedText) : neutral_theme_color(QColor("#D5E7E1"), this));
  const QRect text(kTextInset, 0, width() - kTextInset * 2 - kChevronGap - kChevronSize, height());
  painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, current_label());
  const auto icon = ui_icon(QStringLiteral("chevron-down"), {kChevronSize, kChevronSize});
  icon.paint(&painter, QRect(width() - kTextInset - kChevronSize, (height() - kChevronSize) / 2, kChevronSize, kChevronSize));
}

void CanvasChannelPicker::open_menu() {
  if (choices_.size() < 2 || editor_.session.transaction_active()) return;
  // The mode switch menu's chrome, mapped to the Interface theme current when it opens.
  menu_->setStyleSheet(neutral_theme_style(QStringLiteral(
      "QMenu{background:#242424;color:#D5E7E1;border:1px solid #484A45;padding:5px;}"
      "QMenu::item{padding:7px 28px 7px 12px;border-radius:4px;}"
      "QMenu::item:selected{background:#34534E;}"
      "QMenu::separator{height:1px;background:#484A45;margin:4px 6px;}"
      "QMenu::item:disabled{color:#929A96;}")));
  menu_->clear();
  const auto shown = current();
  QAction* active{};
  for (std::size_t index = 0; index < choices_.size(); ++index) {
    const auto& choice = choices_[index];
    if (choice.view.viewer() && (index == 0 || !choices_[index - 1].view.viewer())) menu_->addSeparator();
    QString text = choice.label;
    if (choice.main) text += QStringLiteral("  (Main)");
    if (choice.data) text += QStringLiteral("  · Data");
    auto* action = menu_->addAction(text);
    action->setObjectName(QStringLiteral("canvasChannel_") + QString::number(index));
    action->setCheckable(true);
    action->setChecked(index == shown);
    action->setToolTip(choice.view.viewer()
        ? QStringLiteral("Show the node the Viewer is connected to in the object's place.")
        : choice.main ? QStringLiteral("Show the Main output: what the object draws and renders.")
                      : QStringLiteral("Show this output in the object's place. The render still shows Main."));
    connect(action, &QAction::triggered, this, [this, view = choice.view] { choose(view); });
    if (index == shown) active = action;
  }
  menu_->ensurePolished();
  menu_->popup(left_aligned_popup_position(*this, menu_->sizeHint()) + QPoint(4, 0));
  if (active) menu_->setActiveAction(active);
}

void CanvasChannelPicker::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) {
    QWidget::mousePressEvent(event);
    return;
  }
  setFocus(Qt::MouseFocusReason);
  open_menu();
  event->accept();
}

void CanvasChannelPicker::keyPressEvent(QKeyEvent* event) {
  const auto key = event->key();
  if (key == Qt::Key_Down || key == Qt::Key_Menu || key == Qt::Key_Space || key == Qt::Key_Return ||
      key == Qt::Key_Enter) {
    open_menu();
    event->accept();
    return;
  }
  // 1 to 9 pick a choice directly.
  if (key >= Qt::Key_1 && key <= Qt::Key_9) {
    const auto index = static_cast<std::size_t>(key - Qt::Key_1);
    if (index < choices_.size()) {
      choose(choices_[index].view);
      event->accept();
      return;
    }
  }
  QWidget::keyPressEvent(event);
}

}  // namespace vecto::ui::windows
