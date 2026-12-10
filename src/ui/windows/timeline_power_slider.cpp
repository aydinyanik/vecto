#include "timeline_power_slider.hpp"
#include "attribute_tooltips.hpp"
#include "timeline_clip_range.hpp"
#include "timeline_playback_cache.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

TimelinePowerSlider::TimelinePowerSlider(core::EditorServices& editor, Command command, QWidget* parent)
  : TimelinePowerSlider(editor, std::move(command), std::nullopt, parent) {}

TimelinePowerSlider::TimelinePowerSlider(core::EditorServices& editor, Command command, std::optional<ViewRange> view,
                    QWidget* parent)
  : QWidget(parent), editor_(editor), command_(std::move(command)), view_(std::move(view)) {
  ui::TabletInput::enable_mouse_capture(*this);
  setObjectName(view_ ? QStringLiteral("timelineViewRange") : QStringLiteral("timelinePowerSlider"));
  setAccessibleName(view_ ? QStringLiteral("Dope sheet visible range") : QStringLiteral("Preview range"));
  setToolTip(view_ ? QStringLiteral("Drag end arrows to zoom; drag the bar to pan. Alt resizes both ends. Double-click the bar to frame all.") :
      QStringLiteral("Drag end arrows to resize the preview range; drag the bar to move it. Alt resizes both ends. Right-click for preview playback."));
  setMinimumWidth(260); setFixedHeight(34);
  setFocusPolicy(Qt::StrongFocus); setMouseTracking(true);
  for (int i = 0; i < 2; ++i) {
    auto* field = new ui::ScrubbableDoubleSpinBox(this); fields_[i] = field;
    field->setCompactLayout(true);
    field->installEventFilter(this);
    field->setObjectName(view_ ? (i ? QStringLiteral("timelineViewEnd") : QStringLiteral("timelineViewStart")) :
        (i ? QStringLiteral("timelinePreviewEnd") : QStringLiteral("timelinePreviewStart")));
    field->setAccessibleName(view_ ? (i ? QStringLiteral("Visible end frame") : QStringLiteral("Visible start frame")) :
        (i ? QStringLiteral("Preview end frame") : QStringLiteral("Preview start frame")));
    field->setToolTip(field->accessibleName()); field->setSuffix(QStringLiteral(" F"));
    field->setDecimals(0); field->setSingleStep(1); field->setScrubStep(1);
    field->setScrubModifierSteps(1, 10); field->setDefaultValue(i ? core::TimelineIntent{}.playback_end : 0);
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, i](double value) {
      if (refreshing_) return;
      if (!numeric_) { baseline_ = current_range(); numeric_ = true; }
      const auto range = current_range();
      apply_range(i ? range.playback_start : static_cast<int>(value),
                  i ? static_cast<int>(value) : range.playback_end);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { numeric_ = false; });
    field->setEditingCanceledCallback([this] { cancel(); });
  }
  refresh();
}

void TimelinePowerSlider::refresh() {
  refreshing_ = true;
  const auto range = current_range(), scene = full_range();
  fields_[0]->setRange(scene.playback_start, range.playback_end);
  fields_[1]->setRange(range.playback_start, scene.playback_end);
  fields_[0]->setValue(range.playback_start); fields_[1]->setValue(range.playback_end);
  refreshing_ = false; update();
}

QRectF TimelinePowerSlider::barRect() const { return QRectF(76, (height() - 20) / 2.0, std::max(1, width() - 152), 20); }

double TimelinePowerSlider::frameX(double frame) const {
  const auto scene = full_range(); const auto r = barRect();
  return r.left() + 9 + (frame - scene.playback_start) /
      std::max(1.0, double(scene.playback_end) - scene.playback_start) * std::max(1.0, r.width() - 18);
}

QPointF TimelinePowerSlider::handlePoint(bool end) const {
  const auto range = current_range();
  return {frameX(end ? range.playback_end : range.playback_start), barRect().center().y()};
}

void TimelinePowerSlider::cancel() {
  const bool restore = dragging_ || numeric_; dragging_ = numeric_ = false;
  if (mouseGrabber() == this) releaseMouse();
  if (restore) apply_range(baseline_.playback_start, baseline_.playback_end);
}

bool TimelinePowerSlider::eventFilter(QObject* watched, QEvent* e) {
  if (e->type() == QEvent::Enter && (watched == fields_[0] || watched == fields_[1])) {
    hover_part_ = 2; unsetCursor(); update();
  }
  return QWidget::eventFilter(watched, e);
}

void TimelinePowerSlider::enterEvent(QEnterEvent* e) { update_hover(e->position()); }

void TimelinePowerSlider::leaveEvent(QEvent*) { hover_part_ = 2; unsetCursor(); update(); }

void TimelinePowerSlider::resizeEvent(QResizeEvent*) {
  fields_[0]->setGeometry(0, 0, 70, height()); fields_[1]->setGeometry(width() - 70, 0, 70, height());
}

void TimelinePowerSlider::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
  const auto r = barRect();
  p.setPen(control_border_color(theme_color(QColor("#3b3b3b"))));
  p.setBrush(theme_color(QColor("#191919")));
  p.drawRoundedRect(r, ui_corner_radius(4, this), ui_corner_radius(4, this));
  const auto a = handlePoint(false), b = handlePoint(true);
  const QRectF range(a.x() - 8, r.top(), std::max(16.0, b.x() - a.x() + 16), r.height());
  const int active = dragging_ ? part_ : hover_part_;
  auto active_border = theme_color(QColor("#d68c4d"));
  // Endpoint outlines are resize feedback, including in the borderless theme.
  if (active != -1 && active != 1) active_border = control_border_color(active_border);
  paint_timeline_range(p, range, true, true, active,
      {theme_color(QColor("#404040")), control_border_color(theme_color(QColor("#666666"))),
       theme_color(QColor("#594330")), active_border,
       theme_color(QColor("#d0ccc6"))});
}

void TimelinePowerSlider::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton || !barRect().contains(e->position())) return;
  setFocus(); baseline_ = current_range(); origin_ = e->position().x();
  const double da = std::abs(origin_ - handlePoint(false).x()), db = std::abs(origin_ - handlePoint(true).x());
  part_ = da <= 10 && da <= db ? -1 : db <= 10 ? 1 : 0;
  if (part_ == 0 && (origin_ < handlePoint(false).x() || origin_ > handlePoint(true).x())) return;
  dragging_ = true; grabMouse();
}

void TimelinePowerSlider::mouseMoveEvent(QMouseEvent* e) {
  update_hover(e->position());
  if (!dragging_) return;
  const auto scene = full_range();
  const auto delta = static_cast<int>(std::clamp(std::round((e->position().x() - origin_) /
      std::max(1.0, barRect().width() - 18) * std::max(1.0, double(scene.playback_end) - scene.playback_start)), -2e9, 2e9));
  std::int64_t a = baseline_.playback_start, b = baseline_.playback_end;
  if (part_ == 0) {
    const auto shift = std::clamp<std::int64_t>(delta, scene.playback_start - a, scene.playback_end - b);
    a += shift; b += shift;
  } else if (e->modifiers().testFlag(Qt::AltModifier)) {
    const auto outward = std::clamp<std::int64_t>(part_ * std::int64_t(delta), -(b-a)/2,
        std::min(a-scene.playback_start, scene.playback_end-b));
    a -= outward; b += outward;
  } else if (part_ < 0) a = std::clamp<std::int64_t>(a + delta, scene.playback_start, b);
  else b = std::clamp<std::int64_t>(b + delta, a, scene.playback_end);
  apply_range(static_cast<int>(a), static_cast<int>(b));
}

void TimelinePowerSlider::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() == Qt::LeftButton && dragging_) { mouseMoveEvent(e); dragging_ = false; releaseMouse(); update_hover(e->position()); update(); }
}

void TimelinePowerSlider::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  dragging_ = false; if (mouseGrabber() == this) releaseMouse();
  for (int i = 0; i < 2; ++i) if (std::abs(e->position().x() - handlePoint(i != 0).x()) <= 10) {
    fields_[i]->setFocus(); fields_[i]->selectAll(); return;
  }
  const auto scene = full_range(), current = current_range();
  if (current.playback_start == scene.playback_start && current.playback_end == scene.playback_end && previous_)
    apply_range(std::clamp(previous_->playback_start, scene.playback_start, scene.playback_end),
        std::clamp(previous_->playback_end, scene.playback_start, scene.playback_end));
  else { previous_ = current; apply_range(scene.playback_start, scene.playback_end); }
}

void TimelinePowerSlider::keyPressEvent(QKeyEvent* e) {
  if (e->key() == Qt::Key_Escape) { cancel(); return; }
  if (e->matches(QKeySequence::SelectAll)) {
    const auto scene = full_range(); apply_range(scene.playback_start, scene.playback_end); return;
  }
  QWidget::keyPressEvent(e);
}

void TimelinePowerSlider::hideEvent(QHideEvent*) { cancel(); }

void TimelinePowerSlider::contextMenuEvent(QContextMenuEvent* e) {
  if (view_) { e->ignore(); return; }
  QMenu menu(this); auto* preview = menu.addAction(QStringLiteral("Play Preview Range"));
  preview->setCheckable(true); preview->setChecked(editor_.timeline.preview_playback());
  connect(preview, &QAction::toggled, this, [this](bool on) { command_(editor_.timeline.set_preview_playback(on)); });
  auto* trim = menu.addAction(QStringLiteral("Trim Preview Range to Cached Frames"));
  trim->setObjectName(QStringLiteral("timelineTrimPreviewToCache"));
  trim->setEnabled(can_trim_preview_range_to_cache(editor_));
  connect(trim, &QAction::triggered, this, [this] { command_(trim_preview_range_to_cache(editor_)); });
  menu.addSeparator();
  menu.setToolTipsVisible(true);
  auto* render = menu.addAction(QStringLiteral("Set Render Range to Preview Range"));
  render->setObjectName(QStringLiteral("timelinePreviewToRenderRange"));
  render->setToolTip(attribute_tooltip(QStringLiteral("timeline.preview.copy_to_render_range")));
  connect(render, &QAction::triggered, this, [this] { command_(editor_.artboards.set_render_range_to_preview()); });
  append_clip_render_range_action(menu, this, editor_, command_);
  menu.exec(e->globalPos());
}

core::TimelineIntent TimelinePowerSlider::full_range() const { return view_ ? view_->bounds() : editor_.timeline.active_timeline(); }

core::TimelineIntent TimelinePowerSlider::current_range() const { return view_ ? view_->visible() : editor_.timeline.preview_timeline(); }

void TimelinePowerSlider::apply_range(int start, int end) {
  if (view_) { view_->set(start, end); refresh(); }
  else command_(editor_.timeline.set_preview_range(start, end));
}

void TimelinePowerSlider::update_hover(QPointF point) {
  int next = 2;
  if (barRect().contains(point)) {
    const double a = handlePoint(false).x(), b = handlePoint(true).x();
    const double da = std::abs(point.x()-a), db = std::abs(point.x()-b);
    if (da <= 10 && da <= db) next = -1;
    else if (db <= 10) next = 1;
    else if (point.x() > a && point.x() < b) next = 0;
  }
  if (next != hover_part_) { hover_part_ = next; update(); }
  setCursor(system_cursor(next == 2 ? Qt::ArrowCursor : Qt::SizeHorCursor));
}

}  // namespace vecto::ui::windows
