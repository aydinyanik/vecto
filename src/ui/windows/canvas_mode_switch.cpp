#include "canvas_mode_switch.hpp"
#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

namespace {
// Same measurements as the toolbar split dropdowns (Transform, Pivot): 10 px text
// inset, 8 px gap before the 14 px chevron, 10 px inset after it.
constexpr int kTextInset = 10;
constexpr int kChevronGap = 8;
constexpr int kChevronSize = 14;
constexpr int kChevronInset = 10;
}  // namespace

CanvasModeSwitch::CanvasModeSwitch(core::EditorServices& editor, std::function<void()> changed,
                 QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("canvasModeSwitch"));
  setAccessibleName(QStringLiteral("Canvas interaction mode"));
  setFocusPolicy(Qt::StrongFocus);
  setCursor(system_cursor(Qt::PointingHandCursor));
  setToolTip(QStringLiteral("Canvas mode (V toggles between box and Handles)"));
  chevron_ = new QToolButton(this);
  chevron_->setObjectName(QStringLiteral("canvasResizeModeMenuButton"));
  chevron_->setAccessibleName(QStringLiteral("Choose Shape or Transform mode"));
  chevron_->setToolTip(chevron_->accessibleName());
  chevron_->setIcon(ui_icon(QStringLiteral("chevron-down"), {kChevronSize, kChevronSize}));
  chevron_->setIconSize({kChevronSize, kChevronSize});
  // Global button padding/minimums must not enlarge this compact toolbar slot.
  chevron_->setStyleSheet(neutral_theme_style(QStringLiteral(
      "QToolButton{background:transparent;border:0;border-radius:3px;"
      "padding:0;min-width:0;min-height:0;}"
      "QToolButton:hover,QToolButton:focus{background:transparent;}"
      "QToolButton:pressed{background:rgba(0,0,0,28);}")));
  connect(chevron_, &QToolButton::clicked, this, [this] { open_menu(); });
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("canvasResizeModeMenu"));
  menu_->setStyleSheet(neutral_theme_style(QStringLiteral(
      "QMenu{background:#242424;color:#D5E7E1;border:1px solid #484A45;padding:5px;}"
      "QMenu::item{padding:7px 28px 7px 12px;border-radius:4px;}"
      "QMenu::item:selected{background:#34534E;}"
      "QMenu::item:disabled{color:#929A96;}")));
  shape_ = menu_->addAction(QStringLiteral("Shape"));
  transform_ = menu_->addAction(QStringLiteral("Transform"));
  shape_->setCheckable(true);
  transform_->setCheckable(true);
  connect(shape_, &QAction::triggered, this, [this] { choose_resize(core::CanvasResizeMode::shape); });
  connect(transform_, &QAction::triggered, this, [this] { choose_resize(core::CanvasResizeMode::transform); });
  bind_attribute_help(this, QStringLiteral("canvas.selection.resize"));
  bind_attribute_help(chevron_, QStringLiteral("canvas.selection.resize"));
  sync();
}

void CanvasModeSwitch::set_mask_selection(bool masks) {
  if (mask_selection_ == masks) return;
  mask_selection_ = masks;
  if (masks) menu_->hide();
  sync();
}

void CanvasModeSwitch::set_transform_only(bool transform_only) {
  if (transform_only_ == transform_only) return;
  transform_only_ = transform_only;
  if (transform_only) menu_->hide();
  sync();
}

bool CanvasModeSwitch::second_active() const {
  if (mask_selection_) return editor_.masks.mask_mode();
  return handles_applicable_ && (!box_applicable_ ||
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets);
}

void CanvasModeSwitch::set_mode_applicability(bool box, bool handles) {
  box_applicable_ = box;
  handles_applicable_ = handles;
  if (!editor_.session.transaction_active() && !mask_selection_) {
    if (box_applicable_ && !handles_applicable_ &&
        editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets)
      editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::transform_box);
    else if (!box_applicable_ && handles_applicable_ &&
             editor_.tools.widget_mode() == core::CanvasWidgetMode::transform_box)
      editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::parameter_widgets);
  }
  if (!box_applicable_) menu_->hide();
  sync();
}

void CanvasModeSwitch::sync() {
  const bool shape = editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::shape;
  if (mask_selection_)
    setAccessibleDescription(QStringLiteral("Transform the Mask, or show and edit its coverage in Mask mode"));
  else if (transform_only_)
    setAccessibleDescription(box_applicable_ && handles_applicable_
        ? QStringLiteral("Transform box or Handles")
        : box_applicable_ ? QStringLiteral("Transform box") : QStringLiteral("Parameter Handles"));
  else if (box_applicable_ && handles_applicable_)
    setAccessibleDescription(shape
        ? QStringLiteral("Shape box or Handles; dropdown changes the box to Transform")
        : QStringLiteral("Transform box or Handles; dropdown changes the box to Shape"));
  else if (box_applicable_)
    setAccessibleDescription(shape ? QStringLiteral("Shape box")
                                   : QStringLiteral("Transform box"));
  else
    setAccessibleDescription(QStringLiteral("Parameter Handles"));
  shape_->setChecked(shape);
  transform_->setChecked(!shape);
  chevron_->setVisible(box_applicable_ && !mask_selection_ && !transform_only_);
  chevron_->setEnabled(box_applicable_ && !editor_.session.transaction_active());
  update_layout();
  // The canvas overlay pass syncs every played frame: an unchanged switch must not repaint, or the
  // window commits again on every frame and the compositor shows canvas frames unevenly.
  const std::array<int, 8> painted{box_applicable_, handles_applicable_, second_active(), editing_active_,
                                   shape, mask_selection_, transform_only_, box_end_};
  if (painted == painted_) return;
  painted_ = painted;
  update();
}

void CanvasModeSwitch::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (chevron_ && (event->type() == QEvent::FontChange ||
                   event->type() == QEvent::ApplicationFontChange ||
                   event->type() == QEvent::StyleChange))
    update_layout();
}

void CanvasModeSwitch::paintEvent(QPaintEvent*) {
  // Same chrome as the Snapping control: a dark base, the shared highlight fill on the
  // active segment, and the theme's control outline (hidden in borderless themes).
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QPainterPath outline;
  const qreal radius = ui_corner_radius(7, this);
  outline.addRoundedRect(frame, radius, radius);
  painter.fillPath(outline, neutral_theme_color(QColor("#191A18"), this));
  const bool handles = second_active();
  const QRect box(0, 0, box_applicable_ ? box_end_ : 0, height());
  const int parameter_start = box_applicable_ ? box_end_ : 0;
  const QRect parameters(parameter_start, 0,
                         handles_applicable_ ? width() - parameter_start : 0, height());
  if (editing_active_) {
    painter.save();
    painter.setClipPath(outline);
    painter.fillRect(handles ? parameters : box, palette().color(QPalette::Highlight));
    painter.restore();
  }
  const QColor border =
      control_border_color(neutral_theme_color(QColor("#3A3A3A"), this), this);
  painter.setPen(QPen(border, 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(outline);
  if (box_applicable_ && handles_applicable_) {
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.drawLine(box_end_, 1, box_end_, height() - 2);
    painter.setRenderHint(QPainter::Antialiasing);
  }
  painter.setFont(label_font());
  if (box_applicable_)
    draw_option(painter, box, box_label(), editing_active_ && !handles);
  if (handles_applicable_)
    draw_option(painter, parameters,
                mask_selection_ ? QStringLiteral("Mask") : QStringLiteral("Handles"),
                editing_active_ && handles);
}

void CanvasModeSwitch::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) { QWidget::mousePressEvent(event); return; }
  setFocus(Qt::MouseFocusReason);
  if (box_applicable_ && (!handles_applicable_ || event->position().x() < box_end_)) {
    // The label half is a button: it activates the box, and once active it cycles
    // Shape and Transform. The chevron, a child button, still opens the menu.
    const bool box_active = editing_active_ && !second_active();
    if (box_active && !mask_selection_ && !transform_only_)
      choose_resize(editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::shape
          ? core::CanvasResizeMode::transform : core::CanvasResizeMode::shape);
    else
      choose(core::CanvasWidgetMode::transform_box);
  } else if (handles_applicable_)
    choose(core::CanvasWidgetMode::parameter_widgets);
  event->accept();
}

void CanvasModeSwitch::keyPressEvent(QKeyEvent* event) {
  if (box_applicable_ && !mask_selection_ && !transform_only_ &&
      (event->key() == Qt::Key_Down || event->key() == Qt::Key_Menu)) {
    open_menu(); event->accept(); return;
  }
  if (event->key() == Qt::Key_1 || event->key() == Qt::Key_Left) {
    choose(box_applicable_ ? core::CanvasWidgetMode::transform_box
                           : core::CanvasWidgetMode::parameter_widgets);
    event->accept(); return;
  }
  if (handles_applicable_ && box_applicable_ &&
      (event->key() == Qt::Key_2 || event->key() == Qt::Key_Right)) {
    choose(core::CanvasWidgetMode::parameter_widgets); event->accept(); return;
  }
  if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    if (box_applicable_ && handles_applicable_)
      choose(second_active() ? core::CanvasWidgetMode::transform_box : core::CanvasWidgetMode::parameter_widgets);
    else if (box_applicable_)
      choose(core::CanvasWidgetMode::transform_box);
    else if (handles_applicable_)
      choose(core::CanvasWidgetMode::parameter_widgets);
    event->accept(); return;
  }
  QWidget::keyPressEvent(event);
}

QString CanvasModeSwitch::box_label() const {
if (mask_selection_ || transform_only_) return QStringLiteral("Transform");
return editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::shape
? QStringLiteral("Shape") : QStringLiteral("Transform");
}

QFont CanvasModeSwitch::label_font() const {
QFont value = font();
value.setWeight(QFont::Normal);
value.setPixelSize(12);
return value;
}

void CanvasModeSwitch::update_layout() {
  const QFontMetrics metrics(label_font(), this);
  // Shared paint/hit boundary follows the label; no Transform-sized empty
  // space is reserved for Shape, even while Handles is the active segment.
  const int text_x = kTextInset;
  const bool chevron = !mask_selection_ && !transform_only_;
  if (box_applicable_) {
    box_end_ = text_x + metrics.horizontalAdvance(box_label()) +
        (chevron ? kChevronGap + kChevronSize + kChevronInset : kTextInset);
    const int chevron_x = box_end_ - kChevronInset - kChevronSize - 3;
    chevron_->setGeometry(chevron_x, 1, kChevronSize + 6, 26);
  } else {
    box_end_ = 0;
  }
  const int handles_width = handles_applicable_
      ? text_x + metrics.horizontalAdvance(mask_selection_ ? QStringLiteral("Mask")
                                                           : QStringLiteral("Handles")) + kTextInset
      : 0;
  setFixedSize(box_end_ + handles_width, 28);
}

void CanvasModeSwitch::open_menu() {
  if (!box_applicable_ || transform_only_ || editor_.session.transaction_active()) return;
  sync();
  menu_->ensurePolished();
  menu_->popup(left_aligned_popup_position(*this, menu_->sizeHint()) + QPoint(4, 0));
  menu_->setActiveAction(editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::shape
      ? shape_ : transform_);
}

void CanvasModeSwitch::choose_resize(core::CanvasResizeMode mode) {
  if (editor_.session.transaction_active()) return;
  editor_.tools.set_canvas_resize_mode(mode);
  editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::transform_box);
  sync(); changed_();
}

void CanvasModeSwitch::draw_option(QPainter& painter, const QRect& bounds,
                                   const QString& label, bool active) const {
  painter.setPen(active ? palette().color(QPalette::HighlightedText)
                        : neutral_theme_color(QColor("#929A96"), this));
  painter.drawText(bounds.adjusted(kTextInset, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, label);
}

void CanvasModeSwitch::choose(core::CanvasWidgetMode mode) {
  if (mask_selection_) {
    if (editor_.session.transaction_active()) return;
    editor_.masks.set_mask_mode(mode == core::CanvasWidgetMode::parameter_widgets);
    sync(); changed_(); return;
  }
  if (editor_.session.transaction_active() || (editing_active_ && editor_.tools.widget_mode() == mode)) return;
  editor_.tools.set_canvas_widget_mode(mode);
  sync(); changed_();
}

}  // namespace vecto::ui::windows
