#include "spline_profile_editor.hpp"
#include "spline_profile_paint.hpp"
#include "curve_presets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/hsv_curves.hpp"
#include "ui_theme_colors.hpp"
#include <tuple>

namespace vecto::ui::windows {

void SplineProfileEditor::setGestureCallbacks(GestureCallbacks callbacks) { gestures_=std::move(callbacks); }

void SplineProfileEditor::setProfile(const std::vector<core::SplineProfilePoint>& profile) {
  if(dragging_ || profile_==profile)return;
  profile_=profile;
  selected_ids_=effective_profile_selection(profile_,std::move(selected_ids_));
  selected_=selected_ids_.empty() ? 0 : std::size_t(std::ranges::find(profile_,selected_ids_.front(),&core::SplineProfilePoint::id)-profile_.begin());
  refresh_accessible_point();update();
}

void SplineProfileEditor::setCurvePresentation(QPen active_pen, std::vector<ReferenceCurve> references,
                          bool identity_diagonal, bool tonal_axes) {
  active_pen_ = std::move(active_pen);
  reference_curves_ = std::move(references);
  identity_diagonal_ = identity_diagonal;
  tonal_axes_ = tonal_axes;
  // Once opted in, retain description ownership even if axes are later hidden.
  if (tonal_axes_) setProperty("dynamicAnimationDescription", true);
  refresh_accessible_point();
  update();
}

SplineProfileEditor::SplineProfileEditor(core::EditorServices& editor, Owner owner, core::Uuid target,
                    std::string profile_key,
                    std::vector<core::SplineProfilePoint> profile,
                    double minimum_value, double maximum_value,
                    std::vector<core::Uuid> selection,
                    std::function<void(std::vector<core::Uuid>)> selection_changed,
                    std::function<void()> committed,
                    std::function<void()> preview,
                    std::function<void(QString)> failed,
                    QWidget* parent,
                    ApplyCallback apply_callback,
                    std::optional<std::vector<core::SplineProfilePoint>> default_value)
  : QWidget(parent), editor_(editor), owner_(owner), target_(std::move(target)),
      profile_key_(std::move(profile_key)), profile_(std::move(profile)),
      minimum_value_(minimum_value), maximum_value_(maximum_value),
      selected_ids_(std::move(selection)),
      selection_changed_(std::move(selection_changed)),
      committed_(std::move(committed)), preview_(std::move(preview)),
      failed_(std::move(failed)), apply_callback_(std::move(apply_callback)),
      pointer_updates_(this, [this](QPointF position) { apply_pointer(position); }) {
  selected_ids_ = effective_profile_selection(profile_, std::move(selected_ids_));
  if (!selected_ids_.empty()) {
    const auto selected = std::ranges::find(
        profile_, selected_ids_.front(), &core::SplineProfilePoint::id);
    if (selected != profile_.end())
      selected_ = static_cast<std::size_t>(selected - profile_.begin());
  }
  setObjectName(QStringLiteral("SplineProfileCurve_") +
                QString::fromStdString(profile_key_));
  setAccessibleName(QStringLiteral("%1 Bézier curve editor")
                        .arg(QString::fromStdString(profile_key_)));
  setAccessibleDescription(QStringLiteral(
      "Drag curve points and tangent handles. Double-click to add a point; "
      "right-click an interior point to remove it."));
  setToolTip(accessibleDescription());
  setFocusPolicy(Qt::StrongFocus);
  setMinimumHeight(190);
  setDefaultValue(default_value.value_or(linear_profile_default(minimum_value, maximum_value)));
}

void SplineProfileEditor::setDefaultValue(std::vector<core::SplineProfilePoint> value) {
  default_value_ = std::move(value);
  setProperty("hasPropertyReset", true);
}

const std::vector<core::SplineProfilePoint>& SplineProfileEditor::defaultValue() const noexcept { return default_value_; }

void SplineProfileEditor::setWholeProfileApplyCallback(ApplyCallback callback) { whole_profile_apply_ = std::move(callback); }

void SplineProfileEditor::setAdjacentHandleBounds(bool enabled) { adjacent_handles_ = enabled; }

void SplineProfileEditor::setRangePresentation(bool circular,double rotation,QString input,QString output,double hue_offset) {
  range_axes_=true;circular_=circular;axis_rotation_=rotation-std::floor(rotation);
  hue_offset_=hue_offset-std::floor(hue_offset);
  if (circular_) core::normalize_hsv_seam(profile_);
  input_label_=std::move(input);output_label_=std::move(output);tonal_axes_=true;update();
}
void SplineProfileEditor::setSampleMarker(std::optional<double> input) {sample_marker_=input;update();}

void SplineProfileEditor::setCorrespondingPointCount(std::size_t count, bool mixed) {
  corresponding_count_ = count; mixed_topology_ = mixed;
}

void SplineProfileEditor::editValue(std::vector<core::SplineProfilePoint> value, bool preserve_ids) {
  if (dragging_ || editor_.session.transaction_active()) { failed_("Finish the active edit first"); return; }
  if (value.size() < 2) { failed_("A profile requires two endpoints"); return; }
  auto next = preserve_ids ? std::move(value) : default_points_with_ids(std::move(value), profile_);
  if (!apply(next, false, !preserve_ids)) return;
  profile_ = std::move(next); selected_ = 0; selected_ids_ = {profile_.front().id};
  const QPointer<SplineProfileEditor> alive(this);
  update(); notify_selection();
  if (alive) committed_();
}

void SplineProfileEditor::selectPoint(core::Uuid point) {
  const auto found = std::ranges::find(profile_, point, &core::SplineProfilePoint::id);
  if (!dragging_ && found != profile_.end()) select_anchor(std::size_t(found-profile_.begin()), false, false);
}

bool SplineProfileEditor::editSelectedPointCoordinate(bool input, double coordinate) {
  if (dragging_ || selected_ids_.size() != 1 || !std::isfinite(coordinate)) return false;
  const auto selected = std::ranges::find(profile_, selected_ids_.front(), &core::SplineProfilePoint::id);
  if (selected == profile_.end()) return false;
  selected_ = static_cast<std::size_t>(selected - profile_.begin());
  if (!point_editable(selected_)) return false;
  auto next = profile_;
  auto& point = next[selected_];
  if (input) {
    if (selected_ == 0 || selected_ + 1 == next.size()) return false;
    const double low = next[selected_ - 1].position + 0.001;
    const double high = next[selected_ + 1].position - 0.001;
    if (low > high) return false;
    point.position = std::clamp(coordinate, low, high);
  } else {
    point.value = std::clamp(coordinate, minimum_value_, maximum_value_);
  }
  if (selected_ > 0) clamp_handles(next, selected_ - 1);
  clamp_handles(next, selected_);
  if (selected_ + 1 < next.size()) clamp_handles(next, selected_ + 1);
  if (!apply(next, false)) return false;
  profile_ = std::move(next);
  refresh_accessible_point();
  update();
  return true;
}

bool SplineProfileEditor::cancelGesture() {
  pointer_updates_.discard();
  if (!dragging_) return false;
  dragging_ = false;
  if (mouseGrabber() == this) releaseMouse();
  if(gestures_.cancel)gestures_.cancel();else (void)editor_.session.cancel_transaction();
  profile_ = before_;
  setProperty("vectoMixed", before_mixed_);
  refresh_accessible_point();
  update();
  committed_();
  return true;
}

bool SplineProfileEditor::gestureActive() const noexcept { return dragging_; }

const std::vector<core::Uuid>& SplineProfileEditor::selected_point_ids() const noexcept {
return selected_ids_;
}

const std::vector<core::SplineProfilePoint>& SplineProfileEditor::profile() const noexcept { return profile_; }

QRectF SplineProfileEditor::plotRect() const {
const int gutter = tonal_axes_ ? std::max(40, fontMetrics().height() + 24) : 12;
return QRectF(gutter, 12, std::max(1, width() - gutter - 12),
  std::max(1, height() - gutter - 12));
}

void SplineProfileEditor::restoreSelectedPoints(std::vector<core::Uuid> points) {
  std::erase_if(points, [this](const auto& id) {
    return std::ranges::find(profile_, id, &core::SplineProfilePoint::id) == profile_.end();
  });
  selected_ids_ = std::move(points);
  selected_ = selected_ids_.empty() ? profile_.size() : static_cast<std::size_t>(
      std::ranges::find(profile_, selected_ids_.front(), &core::SplineProfilePoint::id) - profile_.begin());
  notify_selection(); update();
}

void SplineProfileEditor::setHistogram(HistogramPresentation presentation) { histogram_ = std::move(presentation); update(); }

bool SplineProfileEditor::event(QEvent* event) {
  if (event->type() == QEvent::DynamicPropertyChange &&
      property("dynamicAnimationDescription").toBool()) {
    const auto& name = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
    if (name == "vectoMixed" || name == "animationStatusTip") refresh_accessible_point();
  }
  return QWidget::event(event);
}

void SplineProfileEditor::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.fillRect(rect(), theme_color(QColor(hasFocus() ? QStringLiteral("#343631") : QStringLiteral("#262725"))));
  const QRectF graph = graph_rect();
  paint_histogram(painter, graph, histogram_);
  paint_profile_grid(painter, graph, *this);
  if (tonal_axes_) {
    // Tonal gutters reserve room for strips and labels, never cover the curve.
    QLinearGradient input(graph.bottomLeft(), graph.bottomRight());
    input.setColorAt(0, Qt::black);
    input.setColorAt(1, Qt::white);
    if (circular_) for (int i=0;i<=36;++i)
      input.setColorAt(i/36.0,QColor::fromHsvF(std::fmod(i/36.0+axis_rotation_+hue_offset_,1.0),1,1));
    painter.fillRect(QRectF(graph.left(), graph.bottom() + 6, graph.width(), 6), input);
    QLinearGradient output(graph.bottomLeft(), graph.topLeft());
    output.setColorAt(0, Qt::black);
    output.setColorAt(1, Qt::white);
    painter.fillRect(QRectF(graph.left() - 12, graph.top(), 6, graph.height()), output);
    painter.save();
    painter.setPen(theme_color(QColor(QStringLiteral("#D8D8D8"))));
    const int label_height = painter.fontMetrics().height();
    painter.drawText(QRectF(graph.left(), graph.bottom() + 18, graph.width(), label_height),
                     Qt::AlignCenter, input_label_);
    painter.translate(6 + label_height / 2.0, graph.center().y());
    painter.rotate(-90);
    painter.drawText(QRectF(-graph.height() / 2.0, -label_height / 2.0,
                           graph.height(), label_height),
                     Qt::AlignCenter, output_label_);
    painter.restore();
  }
  if (property("vectoMixed").toBool()) {
    painter.setPen(theme_color(QColor(QStringLiteral("#BFC0BA"))));
    painter.drawText(graph.adjusted(8, 6, -8, -6), Qt::AlignTop | Qt::AlignRight,
                     QStringLiteral("—"));
  }
  if (profile_.size() < 2) return;

  painter.save();
  painter.setClipRect(graph.adjusted(-2, -2, 2, 2));
  if (range_axes_) {
    painter.setPen(QPen(theme_color(QColor("#686A65")),1,Qt::DashLine));
    painter.drawLine(QPointF(graph.left(),graph.center().y()),QPointF(graph.right(),graph.center().y()));
    if (sample_marker_) {
      const auto x=view(*sample_marker_,0).x();
      painter.setPen(QPen(theme_color(QColor("#D8D8D8")),1,Qt::DotLine));
      painter.drawLine(QPointF(x,graph.top()),QPointF(x,graph.bottom()));
    }
  }
  if (identity_diagonal_) {
    painter.setPen(QPen(QColor(QStringLiteral("#686A65")), 1, Qt::DotLine));
    painter.drawLine(graph.bottomLeft(), graph.topRight());
  }
  for (const auto& reference : reference_curves_) {
    painter.setPen(reference.pen);
    painter.drawPath(curve_path(reference.points));
  }
  auto pen=active_pen_;pen.setColor(theme_color(pen.color()));painter.setPen(pen);
  painter.drawPath(curve_path(profile_));
  painter.restore();
  const QColor accent = theme_color(active_pen_.color());

  paint_profile_tangents(painter, profile_, [this](double x, double y) { return view(x, y); }, selected_);
  paint_profile_points(painter, profile_, [this](double x, double y) { return view(x, y); }, accent,
      *this, [this](const core::Uuid& id) { return is_selected(id); });
}

void SplineProfileEditor::mousePressEvent(QMouseEvent* event) {
  const auto hit = hit_test(event->position());
  if (event->button() == Qt::RightButton) {
    if (!dragging_ && hit && hit->part == Part::anchor) select_anchor(hit->index, false, false);
    event->accept(); // The context event opens one mouse/keyboard-accessible menu.
    return;
  }
  if (event->button() != Qt::LeftButton || !hit) return;
  if (hit->part == Part::anchor) {
    const bool toggle = event->modifiers().testFlag(Qt::ControlModifier);
    const bool additive = event->modifiers().testFlag(Qt::ShiftModifier);
    select_anchor(hit->index, additive, toggle);
    if (toggle || additive) { setFocus(Qt::MouseFocusReason); update(); return; }
  }
  if (!point_editable(hit->index)) { setFocus(Qt::MouseFocusReason); return; }
  const auto begun = gestures_.begin ? core::ActionResult{gestures_.begin(),{}} : editor_.session.begin_transaction(owner_ == Owner::noise ? "Edit Noise Remap Curve" : owner_ == Owner::field
      ? "Edit Field Remap Curve" : owner_ == Owner::effect
          ? "Edit Color Adjustment Curve" : "Edit Effector Remap Curve");
  if (!begun.ok) {
    failed_(QString::fromStdString(begun.message));
    return;
  }
  selected_ = hit->index;
  active_part_ = hit->part;
  before_ = profile_;
  before_mixed_ = property("vectoMixed").toBool();
  press_position_ = event->position();
  pointer_modifiers_ = event->modifiers();
  pointer_moved_ = false;
  pointer_updates_.begin_gesture();
  dragging_ = true;
  grabMouse();
  setFocus(Qt::MouseFocusReason);
  update();
}

void SplineProfileEditor::contextMenuEvent(QContextMenuEvent* event) {
  show_point_menu(event->reason() == QContextMenuEvent::Keyboard
      ? mapToGlobal(rect().center()) : event->globalPos());
  event->accept();
}

void SplineProfileEditor::mouseMoveEvent(QMouseEvent* event) {
  if (!dragging_) return;
  event->accept();
  if (!pointer_moved_ && event->position() == press_position_) return;
  pointer_moved_ = true;
  pointer_modifiers_ = event->modifiers();
  pointer_updates_.offer(event->position());
}

void SplineProfileEditor::mouseReleaseEvent(QMouseEvent* event) {
  if (!dragging_ || event->button() != Qt::LeftButton) return;
  const QPointer<SplineProfileEditor> alive(this);
  pointer_modifiers_ = event->modifiers();
  if (pointer_moved_ || event->position() != press_position_)
    pointer_updates_.flush(event->position());
  if (!alive || !dragging_) return;
  dragging_ = false;
  releaseMouse();
  const auto result = gestures_.finish ? (gestures_.finish(),core::ActionResult{true,{}}) : editor_.session.commit_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  committed_();
  if (alive) update();
}

void SplineProfileEditor::hideEvent(QHideEvent* event) {
  const QPointer<SplineProfileEditor> alive(this);
  cancelGesture();
  if (alive) QWidget::hideEvent(event);
}

void SplineProfileEditor::mouseDoubleClickEvent(QMouseEvent* event) {
  if (mixed_topology_ || event->button() != Qt::LeftButton || profile_.size() >= 64) return;
  if (tonal_axes_ && !plotRect().contains(event->position())) return;
  const core::Point model = value(event->position());
  if (model.x <= 0.001 || model.x >= 0.999) return;
  auto next = profile_;
  const auto insertion = std::ranges::upper_bound(
      next, model.x, {}, &core::SplineProfilePoint::position);
  const std::size_t index = static_cast<std::size_t>(insertion - next.begin());
  const double left = next[index - 1].position;
  const double right = next[index].position;
  next.insert(insertion, {core::make_uuid_v7(), model.x,
      std::clamp(model.y, minimum_value_, maximum_value_),
      {-(model.x - left) / 3.0, 0.0}, {(right - model.x) / 3.0, 0.0}});
  clamp_handles(next, index - 1);
  clamp_handles(next, index);
  clamp_handles(next, index + 1);
  if (apply(next, false)) {
    profile_ = std::move(next);
    selected_ = index;
    selected_ids_ = {profile_[index].id};
    notify_selection();
    committed_();
    update();
  }
}

void SplineProfileEditor::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && cancelGesture()) return;
  if (tonal_axes_ && (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown ||
                      event->key() == Qt::Key_Home || event->key() == Qt::Key_End)) {
    event->accept();
    if (dragging_ || editor_.session.transaction_active() || profile_.empty()) return;
    auto index = std::min(selected_, profile_.size() - 1);
    if (event->key() == Qt::Key_PageUp && index > 0) --index;
    if (event->key() == Qt::Key_PageDown && index + 1 < profile_.size()) ++index;
    if (event->key() == Qt::Key_Home) index = 0;
    if (event->key() == Qt::Key_End) index = profile_.size() - 1;
    if (selected_ == index && selected_ids_.size() == 1 && selected_ids_.front() == profile_[index].id) return;
    selected_ = index;
    selected_ids_ = {profile_[index].id};
    update();
    notify_selection();
    return;
  }
  if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
      !dragging_) {
    remove_selected_points();
    return;
  }
  if (!dragging_ && selected_ < profile_.size() && point_editable(selected_) &&
      (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
       event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
    auto next = profile_;
    auto& point = next[selected_];
    const double step = event->modifiers().testFlag(Qt::ShiftModifier) ? 0.02 : 0.005;
    if (event->key() == Qt::Key_Up) point.value += step;
    if (event->key() == Qt::Key_Down) point.value -= step;
    if (selected_ > 0 && selected_ + 1 < next.size()) {
      if (event->key() == Qt::Key_Left) point.position -= step;
      if (event->key() == Qt::Key_Right) point.position += step;
      point.position = std::clamp(point.position,
          next[selected_ - 1].position + 0.001,
          next[selected_ + 1].position - 0.001);
    }
    point.value = std::clamp(point.value, minimum_value_, maximum_value_);
    if (selected_ > 0) clamp_handles(next, selected_ - 1);
    clamp_handles(next, selected_);
    if (selected_ + 1 < next.size()) clamp_handles(next, selected_ + 1);
    if (next == profile_) return;
    if (apply(next, false)) {
      profile_ = std::move(next); refresh_accessible_point(); committed_(); update();
    }
    return;
  }
  QWidget::keyPressEvent(event);
}

bool SplineProfileEditor::point_editable(std::size_t index) const {
  return !mixed_topology_ || index == 0 || index + 1 == profile_.size() || index + 1 < corresponding_count_;
}

void SplineProfileEditor::apply_pointer(QPointF position) {
  if (!dragging_ || selected_ >= before_.size()) return;
  // Absolute samples use the press-time profile: skipping intermediate events
  // must not retain their destructive clamps on neighbouring tangent handles.
  auto next = before_;
  auto& point = next[selected_];
  const core::Point model = value(position);
  if (active_part_ == Part::anchor) {
    point.position = selected_ == 0 ? 0.0
        : selected_ + 1 == next.size() ? 1.0
        : std::clamp(model.x, next[selected_ - 1].position + 0.001,
                     next[selected_ + 1].position - 0.001);
    point.value = std::clamp(model.y, minimum_value_, maximum_value_);
    if (selected_ > 0) clamp_handles(next, selected_ - 1);
    clamp_handles(next, selected_);
    if (selected_ + 1 < next.size()) clamp_handles(next, selected_ + 1);
  } else {
    const bool incoming = active_part_ == Part::incoming;
    const auto r = graph_rect();
    drag_profile_tangent(next, selected_, incoming, position - press_position_,
        QSizeF(r.width(), r.height() / std::max(1e-12, maximum_value_ - minimum_value_)),
        pointer_modifiers_, adjacent_handles_, minimum_value_, maximum_value_, circular_);
  }
  if (next == profile_) return;
  if (apply(next, true)) {
    profile_ = std::move(next);
    refresh_accessible_point();
    const QPointer<SplineProfileEditor> alive(this);
    preview_();
    if (alive) update();
  }
}

bool SplineProfileEditor::is_selected(const core::Uuid& id) const {
  return std::ranges::find(selected_ids_, id) != selected_ids_.end();
}

void SplineProfileEditor::refresh_accessible_point() {
  if (!property("dynamicAnimationDescription").toBool()) return;
  // Own the live point/mixed/animation suffix, retaining other host diagnostics.
  QString description = accessibleDescription();
  if (!accessible_point_text_.isEmpty()) description.remove(accessible_point_text_);
  description.remove(QStringLiteral("Multiple curve shapes. "));
  accessible_point_text_.clear();
  if (tonal_axes_) {
    accessible_point_text_ = QStringLiteral(
        " Input increases left to right; Output increases bottom to top. "
        "PageUp selects the previous point; PageDown selects the next point; "
        "Home selects the first endpoint; End selects the last endpoint. "
        "Arrow keys nudge; Shift nudges coarsely. Delete removes interior points. "
        "Escape cancels a drag. Tab and Shift+Tab move between controls.");
    if (selected_ < profile_.size()) {
      const auto& point = profile_[selected_];
      accessible_point_text_ += QStringLiteral(" Selected point %1 of %2. Input %3; Output %4.")
          .arg(static_cast<qulonglong>(selected_ + 1))
          .arg(static_cast<qulonglong>(profile_.size()))
          .arg(point.position, 0, 'f', 3).arg(point.value, 0, 'f', 3);
      if (selected_ids_.size() > 1)
        accessible_point_text_ += QStringLiteral(" %1 points selected; numeric companions are disabled.")
            .arg(static_cast<qulonglong>(selected_ids_.size()));
    } else {
      accessible_point_text_ += QStringLiteral(" No point selected.");
    }
    if (property("vectoMixed").toBool())
      accessible_point_text_ += QStringLiteral(" Mixed curve shapes; coordinates describe the representative profile.");
  }
  // The shared tooltip broker adds animationStatusTip itself.
  const auto tooltip = description + accessible_point_text_;
  const auto animation = property("animationStatusTip").toString();
  if (!animation.isEmpty()) accessible_point_text_ += QStringLiteral("\n") + animation;
  description += accessible_point_text_;
  if (description == accessibleDescription()) return;
  setAccessibleDescription(description);
  setToolTip(tooltip);
  QAccessibleEvent changed(this, QAccessible::DescriptionChanged);
  QAccessible::updateAccessibility(&changed);
}

void SplineProfileEditor::notify_selection() {
  refresh_accessible_point();
  selection_changed_(selected_ids_);
}

void SplineProfileEditor::select_anchor(std::size_t index, bool additive, bool toggle) {
  if (index >= profile_.size()) return;
  const core::Uuid id = profile_[index].id;
  const auto found = std::ranges::find(selected_ids_, id);
  if (toggle) {
    if (found == selected_ids_.end()) selected_ids_.push_back(id);
    else if (selected_ids_.size() > 1) selected_ids_.erase(found);
  } else if (additive) {
    if (found == selected_ids_.end()) selected_ids_.push_back(id);
  } else if (found == selected_ids_.end() || selected_ids_.size() == 1) {
    selected_ids_ = {id};
  }
  selected_ = index;
  notify_selection();
  update();
}

void SplineProfileEditor::apply_handle_command(bool zero_length) {
  auto next = profile_;
  for (std::size_t index = 0; index < next.size(); ++index) {
    auto& point = next[index];
    if (!is_selected(point.id) || !point_editable(index)) continue;
    if (zero_length) {
      point.in_handle = {};
      point.out_handle = {};
    } else {
      point.in_handle.y = 0.0;
      point.out_handle.y = 0.0;
    }
  }
  if (apply(next, false)) {
    profile_ = std::move(next);
    committed_();
    update();
  }
}

void SplineProfileEditor::remove_selected_points() {
  if (mixed_topology_) return;
  auto next = profile_;
  std::erase_if(next, [&](const core::SplineProfilePoint& point) {
    const auto found = std::ranges::find(
        profile_, point.id, &core::SplineProfilePoint::id);
    const std::size_t index = static_cast<std::size_t>(found - profile_.begin());
    return index > 0 && index + 1 < profile_.size() && is_selected(point.id);
  });
  if (next.size() == profile_.size() || !apply(next, false)) return;
  profile_ = std::move(next);
  std::erase_if(selected_ids_, [this](const core::Uuid& id) {
    return std::ranges::find(profile_, id, &core::SplineProfilePoint::id) ==
        profile_.end();
  });
  if (selected_ids_.empty()) selected_ids_.push_back(profile_.front().id);
  const auto primary = std::ranges::find(
      profile_, selected_ids_.front(), &core::SplineProfilePoint::id);
  selected_ = static_cast<std::size_t>(primary - profile_.begin());
  notify_selection();
  committed_();
  update();
}

void SplineProfileEditor::apply_tangent_mode(ProfileTangentCommand command) {
  auto next = profile_;
  for (std::size_t i = 0; i < next.size(); ++i)
    if (is_selected(next[i].id) && point_editable(i))
      set_profile_tangent_mode(next, i, command, adjacent_handles_, minimum_value_, maximum_value_);
  if (apply(next, false)) { profile_ = std::move(next); committed_(); update(); }
}

void SplineProfileEditor::show_point_menu(QPoint global_position) {
  if (dragging_ || selected_ids_.empty()) return;
  QPointer<QMenu> menu = new QMenu(this);
  auto* zero_angle = menu->addAction(QStringLiteral("Zero Angle"));
  zero_angle->setObjectName(QStringLiteral("SplineProfileZeroAngle"));
  connect(zero_angle, &QAction::triggered, this, [this] {
    ui::run_field_menu_command(this, this, [this] { apply_handle_command(false); });
  });
  auto* zero_length = menu->addAction(QStringLiteral("Zero Length"));
  zero_length->setObjectName(QStringLiteral("SplineProfileZeroLength"));
  connect(zero_length, &QAction::triggered, this, [this] {
    ui::run_field_menu_command(this, this, [this] { apply_handle_command(true); });
  });
  const bool handles_editable = std::ranges::any_of(profile_, [this](const auto& point) {
    return is_selected(point.id) && point_editable(&point - profile_.data());
  });
  zero_angle->setEnabled(handles_editable); zero_length->setEnabled(handles_editable);
  for (const auto& [label, name, command] : {
      std::tuple{"Break Tangents", "SplineProfileBreakTangents", ProfileTangentCommand::break_handles},
      std::tuple{"Link Tangents", "SplineProfileLinkTangents", ProfileTangentCommand::link_handles},
      std::tuple{"Symmetrize Tangents", "SplineProfileSymmetrizeTangents", ProfileTangentCommand::symmetrize}}) {
    auto* action = menu->addAction(QString::fromLatin1(label));
    action->setObjectName(QString::fromLatin1(name)); action->setEnabled(handles_editable);
    connect(action, &QAction::triggered, this, [this, command] {
      ui::run_field_menu_command(this, this, [this, command] { apply_tangent_mode(command); });
    });
  }
  auto* presets = menu->addMenu(QStringLiteral("Presets"));
  presets->menuAction()->setObjectName(QStringLiteral("SplineProfilePresetsAction"));
  presets->setEnabled(isEnabled() && !circular_);
  presets->menuAction()->setToolTip(QStringLiteral("Easing presets require a non-circular remapping curve."));
  const auto revision = editor_.session.document().mutation_revision();
  const auto session = editor_.session.document_session_generation();
  const auto owners = editor_.session.inspected_selection().ordered;
  for (const auto& preset : curve_presets()) {
    auto* action = presets->addAction(curve_preset_icon(preset.procedure, devicePixelRatioF()),
        QString::fromLatin1(preset.label));
    connect(action, &QAction::triggered, this, [this, preset, revision, session, owners] {
      ui::run_field_menu_command(this, this, [this, preset, revision, session, owners] {
        if (revision != editor_.session.document().mutation_revision() ||
            session != editor_.session.document_session_generation() || owners != editor_.session.inspected_selection().ordered) {
          failed_(QStringLiteral("Curve context changed; reopen the menu.")); return;
        }
        editValue(curve_preset_profile(preset, minimum_value_, maximum_value_));
      });
    });
  }
  menu->addSeparator();
  auto* remove = menu->addAction(selected_ids_.size() > 1
      ? QStringLiteral("Remove Points") : QStringLiteral("Remove Point"));
  remove->setObjectName(QStringLiteral("SplineProfileRemovePoints"));
  remove->setEnabled(!mixed_topology_ && std::ranges::any_of(profile_, [this](const auto& point) {
    const auto found = std::ranges::find(
        profile_, point.id, &core::SplineProfilePoint::id);
    const std::size_t index = static_cast<std::size_t>(found - profile_.begin());
    return index > 0 && index + 1 < profile_.size() && is_selected(point.id);
  }));
  connect(remove, &QAction::triggered, this, [this] {
    ui::run_field_menu_command(this, this, [this] { remove_selected_points(); });
  });
  menu->addSeparator();
  auto* reset = menu->addAction(QStringLiteral("Reset to Default"));
  reset->setObjectName(QStringLiteral("resetToDefault"));
  reset->setEnabled(isEnabled());
  connect(reset, &QAction::triggered, this, [this] {
    ui::run_field_menu_command(this, this, [this] { editValue(defaultValue()); });
  });
  menu->exec(global_position);
  delete menu.data();
}

QPainterPath SplineProfileEditor::curve_path(const std::vector<core::SplineProfilePoint>& points) const {
  QPainterPath path;
  if (points.size() < 2) return path;
  if (circular_) {
    const auto graph=graph_rect();
    for (int i=0;i<=512;++i) {
      const double x=i/512.0;
      const auto y=core::sample_hsv_curve(points,x+axis_rotation_,true);
      const QPointF p{graph.left()+x*graph.width(),graph.bottom()-(y-minimum_value_)/(maximum_value_-minimum_value_)*graph.height()};
      if (i==0) path.moveTo(p);else path.lineTo(p);
    }
    return path;
  }
  return spline_profile_path(points, [this](double x, double y) { return view(x, y); });
}

QRectF SplineProfileEditor::graph_rect() const {
  return plotRect();
}

QPointF SplineProfileEditor::view(double position, double value) const {
  const QRectF graph = graph_rect();
  if (circular_ && axis_rotation_!=0) {position-=axis_rotation_;position-=std::floor(position);}
  const double range = std::max(1.0e-9, maximum_value_ - minimum_value_);
  return {graph.left() + position * graph.width(),
          graph.bottom() - (value - minimum_value_) / range * graph.height()};
}

core::Point SplineProfileEditor::value(QPointF point) const {
  const QRectF graph = graph_rect();
  double position = std::clamp(
      (point.x() - graph.left()) / graph.width(), 0.0, 1.0);
  if (circular_ && axis_rotation_!=0) {position+=axis_rotation_;position-=std::floor(position);}
  const double unit = std::clamp(
      (graph.bottom() - point.y()) / graph.height(), 0.0, 1.0);
  return {position, minimum_value_ + unit * (maximum_value_ - minimum_value_)};
}

auto SplineProfileEditor::hit_test(QPointF position) const -> std::optional<Hit> {
  const auto close = [&](QPointF point) {
    return std::hypot(point.x() - position.x(), point.y() - position.y()) <= 9.0;
  };
  if (selected_ < profile_.size()) {
    const auto& point = profile_[selected_];
    const QPointF anchor = view(point.position, point.value);
    const QPointF incoming = view(point.position + point.in_handle.x,
                                  point.value + point.in_handle.y);
    const QPointF outgoing = view(point.position + point.out_handle.x,
                                  point.value + point.out_handle.y);
    if (selected_ > 0 && std::hypot(incoming.x() - anchor.x(), incoming.y() - anchor.y()) > 5.0 &&
        close(incoming)) return Hit{selected_, Part::incoming};
    if (selected_ + 1 < profile_.size() && std::hypot(outgoing.x() - anchor.x(), outgoing.y() - anchor.y()) > 5.0 &&
        close(outgoing)) return Hit{selected_, Part::outgoing};
  }
  for (std::size_t index = 0; index < profile_.size(); ++index)
    if (close(view(profile_[index].position, profile_[index].value)))
      return Hit{index, Part::anchor};
  return std::nullopt;
}

bool SplineProfileEditor::tangentGestureAt(QPointF position) const {
  const auto hit = hit_test(position);
  return hit && hit->part != Part::anchor && point_editable(hit->index);
}

void SplineProfileEditor::clamp_handles(std::vector<core::SplineProfilePoint>& profile,
                   std::size_t index) const {
  auto& point = profile[index];
  const double left = index == 0 ? 0.0 : profile[index - 1].position;
  const double right = index + 1 == profile.size() ? 1.0
                                                   : profile[index + 1].position;
  point.in_handle.x = std::clamp(point.in_handle.x,
      (adjacent_handles_ ? left : 0.0) - point.position, adjacent_handles_ ? 0.0 : 1.0 - point.position);
  point.out_handle.x = std::clamp(point.out_handle.x,
      adjacent_handles_ ? 0.0 : -point.position, (adjacent_handles_ ? right : 1.0) - point.position);
  point.in_handle.y = std::clamp(point.in_handle.y,
      minimum_value_ - point.value, maximum_value_ - point.value);
  point.out_handle.y = std::clamp(point.out_handle.y,
      minimum_value_ - point.value, maximum_value_ - point.value);
}

bool SplineProfileEditor::apply(std::vector<core::SplineProfilePoint>& profile, bool streaming, bool whole) {
  if (circular_ && profile.size()>=2) {
    // Streamed samples come from the press baseline, not the previous preview.
    // The grabbed endpoint is authoritative; comparing successive previews
    // makes the untouched baseline endpoint win on every other pointer sample.
    if (!whole && selected_ + 1 == profile.size())
      profile.front().value=profile.back().value;
    core::normalize_hsv_seam(profile);
  }
  const auto& callback = whole && whole_profile_apply_ ? whole_profile_apply_ : apply_callback_;
  const auto result = callback ? callback(profile, streaming)
      : owner_ == Owner::field
          ? (streaming ? editor_.fields.stream_field_profile(target_, profile_key_, profile)
                       : editor_.fields.set_field_profile(target_, profile_key_, profile))
          : (streaming ? editor_.fields.stream_effector_profile(target_, profile_key_, profile)
                       : editor_.fields.set_effector_profile(target_, profile_key_, profile));
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    if (streaming && (gestures_.cancel || editor_.session.transaction_active())) {
      pointer_updates_.discard();
      if(gestures_.cancel)gestures_.cancel();else (void)editor_.session.cancel_transaction();
      dragging_ = false;
      if (mouseGrabber() == this) releaseMouse();
      profile_ = before_;
      setProperty("vectoMixed", before_mixed_);
      refresh_accessible_point();
      committed_();
      update();
    }
    return false;
  }
  setProperty("vectoMixed", false);
  return true;
}

}  // namespace vecto::ui::windows
