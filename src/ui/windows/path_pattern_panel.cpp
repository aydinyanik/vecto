#include "path_pattern_panel.hpp"
#include "vecto/core/document_intents.hpp"
#include "../numeric_field.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QScreen>
#include <QtGui/QTabletEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>

namespace vecto::ui::windows {
namespace {
void help(QWidget* widget, const char* suffix) {
  const auto id = QStringLiteral("point_pattern.") + QString::fromLatin1(suffix);
  widget->setObjectName(id);
  bind_attribute_help(widget, id);
  if (auto* numeric = dynamic_cast<ui::ScrubbableDoubleSpinBox*>(widget))
    for (auto* child : numeric->findChildren<QLineEdit*>()) bind_attribute_help(child, id);
}
}
PathPatternPanel::PathPatternPanel(const core::PathIntent& path,
    std::vector<core::PathComponentRef> original, std::optional<core::Uuid> active,
    Callbacks callbacks, QWidget* canvas)
    : QFrame(canvas->window(), Qt::Tool | Qt::FramelessWindowHint), source_(path),
      original_(std::move(original)), active_(active), callbacks_(std::move(callbacks)), canvas_(canvas) {
  for (const auto& contour : path.contours) if (contour.closed) closed_sizes_.push_back(contour.anchors.size());
  setObjectName(QStringLiteral("PathPatternPanel"));
  setWindowTitle(QStringLiteral("Pattern Select"));
  setAttribute(Qt::WA_DeleteOnClose);
  setAttribute(Qt::WA_StyledBackground);
  set_themed_style_sheet(*this, QStringLiteral(
      "#PathPatternPanel{background:#22251F;border:1px solid #3A3A3A;border-radius:6px;}"));
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(10, 8, 10, 10); grid->setSpacing(6);
  grip_ = new QLabel(QStringLiteral("⠿  Pattern Select"), this);
  grip_->setCursor(Qt::SizeAllCursor); help(grip_, "move"); grip_->installEventFilter(this);
  auto* header = new QHBoxLayout;
  header->setContentsMargins(0, 0, 0, 0);
  header->setSpacing(grid->horizontalSpacing());
  header->addWidget(grip_, 1);
  grid->addLayout(header, 0, 0, 1, 4);
  const auto button = [&](const char* id, QStringView icon, bool apply) {
    auto* control = new QToolButton(this);
    control->setFixedSize(26, 26); help(control, id);
    control->setAccessibleName(apply ? QStringLiteral("Apply pattern selection") : QStringLiteral("Cancel pattern selection"));
    set_icon_button(control, icon, control->toolTip(), {18, 18});
    header->addWidget(control);
    connect(control, &QToolButton::clicked, this, [this, apply] { finish(apply); });
  };
  button("apply", u"check", true); button("cancel", u"x", false);
  mode_ = new QComboBox(this); mode_->addItems({QStringLiteral("Select / Skip"), QStringLiteral("Evenly Spaced Count")});
  help(mode_, "mode"); grid->addWidget(mode_, 1, 0, 1, 4);
  const auto numeric = [&](const char* id, const QString& label, int value, int low, int row, int column) {
    auto* field = new ui::ScrubbableDoubleSpinBox(this);
    field->setFieldLabel(label); field->setDecimals(0); field->setRange(low, 1000000);
    field->setSingleStep(1); field->setScrubSnapsToStep(true); field->setValue(value); field->setDefaultValue(value);
    field->setMinimumWidth(125); help(field, id); grid->addWidget(field, row, column, 1, 2);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this] { update_preview(); });
    return field;
  };
  take_ = numeric("select", QStringLiteral("Select"), 1, 1, 2, 0);
  skip_ = numeric("skip", QStringLiteral("Skip"), 1, 0, 2, 2);
  count_ = numeric("count", QStringLiteral("Count"), 12, 1, 3, 0);
  spacing_ = new QComboBox(this); spacing_->addItems({QStringLiteral("Point order"), QStringLiteral("Curve distance")});
  help(spacing_, "spacing"); grid->addWidget(spacing_, 3, 2, 1, 2);
  offset_ = numeric("offset", QStringLiteral("Offset"), 0, -1000000, 4, 0);
  combine_ = new QComboBox(this); combine_->addItems({QStringLiteral("Replace"), QStringLiteral("Add"), QStringLiteral("Subtract"), QStringLiteral("Intersect")});
  help(combine_, "combine"); grid->addWidget(combine_, 4, 2, 1, 2);
  const auto check = [&](const char* id, const QString& label, int row, int column) {
    auto* control = new QCheckBox(label, this); help(control, id); grid->addWidget(control, row, column, 1, 2);
    connect(control, &QCheckBox::toggled, this, [this] { update_preview(); }); return control;
  };
  reverse_ = check("reverse", QStringLiteral("Reverse"), 5, 0);
  from_active_ = check("active", QStringLiteral("From active point"), 5, 2); from_active_->setEnabled(active_.has_value());
  endpoints_ = check("endpoints", QStringLiteral("Keep endpoints"), 6, 0);
  restart_ = check("restart", QStringLiteral("Restart per contour"), 6, 2);
  { const QSignalBlocker blocker(restart_); restart_->setChecked(true); }
  summary_ = new QLabel(this); summary_->setWordWrap(true); grid->addWidget(summary_, 7, 0, 1, 4);
  for (auto* combo : {mode_, spacing_, combine_})
    connect(combo, &QComboBox::currentIndexChanged, this, [this] { update_preview(); });
  // The canvas remains navigable. Left-click point editing is suspended during the preview.
  canvas->installEventFilter(this);
  qApp->installEventFilter(this);
  auto* timer = new QTimer(this); timer->setInterval(150);
  connect(timer, &QTimer::timeout, this, [this] { if (!callbacks_.valid()) finish(false); });
  timer->start();
  setFixedWidth(310);
  update_preview();
}
void PathPatternPanel::open_at_canvas() {
  adjustSize();
  const auto area = canvas_->screen()->availableGeometry();
  const auto origin = canvas_->mapToGlobal(QPoint(canvas_->width() - width() - 12, 12));
  move(std::clamp(origin.x(), area.left(), std::max(area.left(), area.right() - width() + 1)),
       std::clamp(origin.y(), area.top(), std::max(area.top(), area.bottom() - height() + 1)));
  show(); raise(); activateWindow();
}
void PathPatternPanel::update_preview() {
  if (!summary_ || finished_) return;
  core::PointPatternOptions options;
  options.mode = static_cast<core::PointPatternMode>(mode_->currentIndex());
  options.combine = static_cast<core::PointPatternCombine>(combine_->currentIndex());
  options.select = int(take_->value()); options.skip = int(skip_->value()); options.count = int(count_->value());
  options.offset = int(offset_->value()); options.reverse = reverse_->isChecked();
  options.from_active = from_active_->isChecked(); options.keep_endpoints = endpoints_->isChecked();
  options.by_distance = spacing_->currentIndex() == 1; options.restart_contours = restart_->isChecked();
  const bool repeating = options.mode == core::PointPatternMode::repeat;
  take_->setVisible(repeating); skip_->setVisible(repeating); restart_->setVisible(repeating);
  count_->setVisible(!repeating); spacing_->setVisible(!repeating);
  preview_ = source_.select(options, original_, active_);
  const bool seam = repeating && options.skip > 0 && std::ranges::any_of(closed_sizes_, [&](auto size) {
    return size % static_cast<std::size_t>(options.select + options.skip) != 0;
  });
  summary_->setText(QStringLiteral("%1 anchors%2\nEnter applies · Esc cancels").arg(preview_.size())
      .arg(seam ? QStringLiteral(" · Partial repeat at seam") : QString{}));
  callbacks_.preview(preview_);
  adjustSize();
}
void PathPatternPanel::finish(bool apply) {
  if (finished_) return;
  finished_ = true;
  callbacks_.finish(apply && callbacks_.valid(), preview_);
  close();
}
void PathPatternPanel::closeEvent(QCloseEvent* event) {
  if (!finished_) { finished_ = true; callbacks_.finish(false, preview_); }
  callbacks_.repaint_canvas();
  QFrame::closeEvent(event);
}
void PathPatternPanel::moveEvent(QMoveEvent* event) {
  QFrame::moveEvent(event);
  callbacks_.repaint_canvas();
}
bool PathPatternPanel::eventFilter(QObject* watched, QEvent* event) {
  if (finished_) return QFrame::eventFilter(watched, event);
  if (event->type() == QEvent::KeyPress && !QApplication::activePopupWidget()) {
    const auto* key = static_cast<QKeyEvent*>(event);
    auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && (widget == this || isAncestorOf(widget) || widget == canvas_)) {
      if (key->key() == Qt::Key_Escape) { finish(false); return true; }
      if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) { finish(true); return true; }
    }
  }
  if (watched == canvas_ && (event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)) {
    if (static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) return true;
  }
  if (watched == canvas_ && (event->type() == QEvent::TabletPress ||
      event->type() == QEvent::TabletRelease || event->type() == QEvent::TabletMove)) {
    const auto* tablet = static_cast<QTabletEvent*>(event);
    if (tablet->button() == Qt::LeftButton || tablet->buttons().testFlag(Qt::LeftButton)) return true;
  }
  if (watched == grip_) {
    if (event->type() == QEvent::MouseButtonPress) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton) {
        drag_offset_ = mouse->globalPosition().toPoint() - pos();
        dragging_ = !(windowHandle() && windowHandle()->startSystemMove()); return true;
      }
    } else if (event->type() == QEvent::MouseMove && dragging_) {
      move(static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - drag_offset_); return true;
    } else if (event->type() == QEvent::MouseButtonRelease) dragging_ = false;
  }
  return QFrame::eventFilter(watched, event);
}
} // namespace vecto::ui::windows
