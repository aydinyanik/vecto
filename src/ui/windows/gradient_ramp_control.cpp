#include "mixed_value_widgets.hpp"
#include "gradient_ramp_control.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QKeyEvent>
#include <QtWidgets/QComboBox>

namespace vecto::ui::windows {

GradientRampControl::GradientRampControl(Callbacks callbacks, QWidget* parent,
                             std::vector<core::GradientStop> default_value)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  setStyleSheet(QStringLiteral("background:transparent;"));
  setMinimumHeight(72); setMaximumHeight(78);
  setFocusPolicy(Qt::StrongFocus); setMouseTracking(true);
  setAccessibleName(QStringLiteral("Gradient ramp and keys"));
  setAccessibleDescription(QStringLiteral(
      "Click the ramp to add a key. Drag keys horizontally to move them or downward to delete."));
  setStops(default_points_with_ids(default_value, {}));
  setDefaultValue(std::move(default_value));
}

void GradientRampControl::setDefaultValue(std::vector<core::GradientStop> value) {
  default_value_ = value;
  bind_property_default(this, std::move(value),
      [self = QPointer<GradientRampControl>(this)](const auto& next) {
        if (self) self->editValue(next);
      });
}

const std::vector<core::GradientStop>& GradientRampControl::defaultValue() const noexcept { return default_value_; }

void GradientRampControl::editValue(const std::vector<core::GradientStop>& value) {
  if (dragging_) return;
  const QPointer<GradientRampControl> alive(this);
  const auto callbacks = callbacks_;
  if (!callbacks.changed || !callbacks.begin_move || !callbacks.begin_move() || !alive) return;
  const bool accepted = callbacks.changed(value);
  if (!alive) return;
  if (accepted) { if (callbacks.finish_move) callbacks.finish_move(); }
  else if (callbacks.cancel_move) callbacks.cancel_move();
}

void GradientRampControl::setStops(std::vector<core::GradientStop> stops,
              std::optional<core::Uuid> selected) {
  stops_ = std::move(stops);
  std::ranges::sort(stops_, [](const auto& left, const auto& right) {
    if (left.offset != right.offset) return left.offset < right.offset;
    return left.id.text() < right.id.text();
  });
  if (selected && std::ranges::find(stops_, *selected, &core::GradientStop::id) != stops_.end())
    selected_ = *selected;
  else if (std::ranges::find(stops_, selected_, &core::GradientStop::id) == stops_.end())
    selected_ = stops_.empty() ? core::Uuid{} : stops_.front().id;
  update_accessibility(); update();
}

const core::Uuid& GradientRampControl::selectedStop() const noexcept { return selected_; }

void GradientRampControl::setMixedValue(bool mixed) {
  setProperty("vectoMixed",mixed);
  setAccessibleDescription(mixed?QStringLiteral("Multiple gradient values; shown stops belong to the primary selection"):QString{});
  update();
}
void GradientRampControl::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF ramp = ramp_rect();
  const qreal ramp_radius = ui_corner_radius(7.0, this);
  QPainterPath clip; clip.addRoundedRect(ramp, ramp_radius, ramp_radius);
  paint_checkerboard(painter, clip, ramp.toAlignedRect(), 7);
  // Sample at physical-pixel resolution; QLinearGradient would blend the
  // authored stops in RGB and show grey where the rendered ramp stays colorful.
  const int pixels = std::max(2, static_cast<int>(std::ceil(ramp.width() * devicePixelRatioF())));
  QImage gradient(pixels, 1, QImage::Format_ARGB32_Premultiplied);
  for (int x = 0; x < pixels; ++x)
    gradient.setPixelColor(x, 0, qt_color(sampled_color(static_cast<double>(x) / (pixels - 1))));
  painter.save(); painter.setClipPath(clip); painter.drawImage(ramp, gradient); painter.restore();
  if(property("vectoMixed").toBool())paint_mixed_color_swatch(painter,ramp.toAlignedRect(),qRound(ramp_radius));
  painter.setPen(QPen(neutral_theme_color(QColor(QStringLiteral("#454842"))), 1.0));
  painter.setBrush(Qt::NoBrush); painter.drawPath(clip);

  // Midpoint diamonds sit between the stop markers, below the ramp.
  for (std::size_t index = 0; index + 1 < stops_.size(); ++index) {
    const auto center = midpoint_center(index);
    if (!center) continue;
    const auto& owner = stops_[index + 1];
    const bool active = owner.id == hovered_midpoint_ || (dragging_midpoint_ && owner.id == selected_);
    QPainterPath diamond;
    diamond.moveTo(center->x(), center->y() - 4.0);
    diamond.lineTo(center->x() + 4.0, center->y());
    diamond.lineTo(center->x(), center->y() + 4.0);
    diamond.lineTo(center->x() - 4.0, center->y());
    diamond.closeSubpath();
    painter.setPen(QPen(neutral_theme_color(active ? QColor(QStringLiteral("#E48A3A"))
                                                   : QColor(QStringLiteral("#7A7D75"))), active ? 1.6 : 1.1));
    painter.setBrush(neutral_theme_color(QColor(owner.midpoint != 0.5 ? QStringLiteral("#7A7D75")
                                                                              : QStringLiteral("#171815"))));
    painter.drawPath(diamond);
  }

  for (const auto& stop : stops_) {
    const bool selected = stop.id == selected_;
    if (remove_pending_ && selected) continue;
    const bool hovered = stop.id == hovered_;
    const QPointF point{x_for(stop.offset), ramp.bottom() + 17.0};
    QPainterPath marker;
    marker.moveTo(point.x(), ramp.bottom() + 3.0);
    marker.lineTo(point.x() - 4.0, ramp.bottom() + 8.0);
    marker.lineTo(point.x() + 4.0, ramp.bottom() + 8.0);
    marker.closeSubpath();
    painter.setPen(QPen(neutral_theme_color(selected || hovered ? QColor(QStringLiteral("#E48A3A"))
                                 : QColor(QStringLiteral("#555852"))),
                        selected ? 2.5 : 1.2));
    painter.setBrush(neutral_theme_color(QColor(selected && hasFocus() ? QStringLiteral("#343631")
        : QStringLiteral("#171815")))); painter.drawPath(marker);
    QRectF swatch(point.x() - 8.0, ramp.bottom() + 9.0, 16.0, 16.0);
    const qreal swatch_radius = ui_corner_radius(3.0, this);
    QPainterPath swatch_path; swatch_path.addRoundedRect(swatch, swatch_radius, swatch_radius);
    paint_checkerboard(painter, swatch_path, swatch.toAlignedRect(), 5);
    painter.save(); painter.setClipPath(swatch_path);
    painter.fillRect(swatch, hovered ? neutral_theme_color(QColor(QStringLiteral("#E48A3A")))
                                    : qt_color(stop.color)); painter.restore();
    painter.setPen(QPen(neutral_theme_color(remove_pending_ && selected ? QColor(QStringLiteral("#E85D5D")) :
                        selected ? QColor(QStringLiteral("#E48A3A"))
                                 : QColor(QStringLiteral("#555852"))),
                        selected ? 2.0 : 1.0));
    painter.setBrush(Qt::NoBrush); painter.drawPath(swatch_path);
    if (stop_linked_ && stop_linked_(stop.id)) {  // SWATCH-002 stop linked to a color swatch.
      const QRectF corner(swatch.right() - 7.0, swatch.bottom() - 7.0, 8.0, 8.0);
      painter.fillRect(corner, QColor(0, 0, 0, 170));
      painter.drawPixmap(corner.toAlignedRect(), ui_icon_pixmap(u"link", {8, 8}, "#FFFFFF", devicePixelRatioF()));
    }
  }
}

void GradientRampControl::setSwatchHooks(std::function<bool(const core::Uuid&)> stop_linked,
                                         std::function<bool(QDropEvent*, const core::Uuid&, bool)> swatch_drop) {
  stop_linked_ = std::move(stop_linked);
  swatch_drop_ = std::move(swatch_drop);
  setAcceptDrops(static_cast<bool>(swatch_drop_));
  update();
}

void GradientRampControl::dragEnterEvent(QDragEnterEvent* event) { swatch_drag(event, false); }
void GradientRampControl::dragMoveEvent(QDragMoveEvent* event) { swatch_drag(event, false); }
void GradientRampControl::dropEvent(QDropEvent* event) { swatch_drag(event, true); }

void GradientRampControl::swatch_drag(QDropEvent* event, bool drop) {
  const auto* stop = hit_stop(event->position());
  const core::Uuid id = stop ? stop->id : core::Uuid{};
  if (hovered_ != id) { hovered_ = id; update(); }
  if (!swatch_drop_ || !swatch_drop_(event, id, drop)) event->ignore();
  if (drop) { hovered_ = {}; update(); }
}

void GradientRampControl::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !isEnabled()) return;
  setFocus(Qt::MouseFocusReason);
  if (const auto* section = hit_stop(event->position()) ? nullptr : hit_midpoint(event->position())) {
    selected_ = section->id;
    if (callbacks_.selected) callbacks_.selected(selected_);
    drag_origin_ = event->position(); moved_ = false;
    dragging_ = callbacks_.begin_move && callbacks_.begin_move();
    dragging_midpoint_ = dragging_;
    if (dragging_) grabMouse();
    update_accessibility(); update(); event->accept(); return;
  }
  if (const auto* stop = hit_stop(event->position())) {
    selected_ = stop->id;
    if (callbacks_.selected) callbacks_.selected(selected_);
    drag_origin_=event->position(); moved_=false;
    dragging_ = callbacks_.begin_move && callbacks_.begin_move();
    if (dragging_) grabMouse();
    update_accessibility(); update(); event->accept(); return;
  }
  if (ramp_rect().contains(event->position()) && callbacks_.inserted) {
    const double offset = offset_for(event->position().x());
    // An empty ramp has no color under the click: its first stop starts white.
    callbacks_.inserted(offset, stops_.empty() ? core::Color{255, 255, 255, 255} : sampled_color(offset));
    event->accept();
  }
}

void GradientRampControl::mouseMoveEvent(QMouseEvent* event) {
  if (!dragging_) {
    const auto* stop = hit_stop(event->position());
    const core::Uuid next = stop ? stop->id : core::Uuid{};
    const auto* section = stop ? nullptr : hit_midpoint(event->position());
    const core::Uuid next_midpoint = section ? section->id : core::Uuid{};
    if (next != hovered_ || next_midpoint != hovered_midpoint_) {
      hovered_ = next; hovered_midpoint_ = next_midpoint; update();
    }
    return;
  }
  if (!moved_ && (event->position()-drag_origin_).manhattanLength()<QGuiApplication::styleHints()->startDragDistance()) return;
  moved_=true;
  if (dragging_midpoint_) {
    // The dragged section ends at the selected stop.
    const auto found = std::ranges::find(stops_, selected_, &core::GradientStop::id);
    if (found != stops_.end() && found != stops_.begin() && callbacks_.preview_midpoint) {
      const auto previous = std::prev(found);
      const double span = found->offset - previous->offset;
      const double amount = span > 0.0 ? (offset_for(event->position().x()) - previous->offset) / span : 0.5;
      callbacks_.preview_midpoint(selected_,
          std::clamp(amount, core::kGradientMidpointMinimum, core::kGradientMidpointMaximum));
    }
    update(); event->accept(); return;
  }
  remove_pending_ = event->position().y() > height() + 18.0;
  if (!remove_pending_ && callbacks_.preview_move)
    callbacks_.preview_move(selected_, offset_for(event->position().x()));
  update(); event->accept();
}

void GradientRampControl::mouseReleaseEvent(QMouseEvent* event) {
  if (!dragging_ || event->button() != Qt::LeftButton) return;
  if (dragging_midpoint_) {
    dragging_ = false; dragging_midpoint_ = false;
    if (mouseGrabber() == this) releaseMouse();
    if (callbacks_.finish_move) callbacks_.finish_move();
    update(); event->accept(); return;
  }
  if (remove_pending_) {
    if (callbacks_.removed) callbacks_.removed(selected_);
  } else if (moved_ && callbacks_.preview_move) {
    callbacks_.preview_move(selected_, offset_for(event->position().x()));
  }
  dragging_ = false; remove_pending_ = false;
  if (mouseGrabber() == this) releaseMouse();
  if (callbacks_.finish_move) callbacks_.finish_move();
  event->accept();
}

void GradientRampControl::leaveEvent(QEvent* event) {
  if (!dragging_ && (!hovered_.text().empty() || !hovered_midpoint_.text().empty())) {
    hovered_ = {}; hovered_midpoint_ = {}; update();
  }
  QWidget::leaveEvent(event);
}

void GradientRampControl::keyPressEvent(QKeyEvent* event) {
  if (dragging_ && event->key() == Qt::Key_Escape) {
    dragging_ = false; remove_pending_ = false; dragging_midpoint_ = false;
    if (mouseGrabber() == this) releaseMouse();
    if (callbacks_.cancel_move) callbacks_.cancel_move();
    event->accept(); return;
  }
  const auto found = std::ranges::find(stops_, selected_, &core::GradientStop::id);
  if (found != stops_.end() &&
      (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
       event->key() == Qt::Key_Home || event->key() == Qt::Key_End)) {
    if (!callbacks_.begin_move || !callbacks_.begin_move()) return;
    const double step = event->modifiers().testFlag(Qt::ShiftModifier) ? 0.001 : 0.01;
    const double offset = event->key() == Qt::Key_Home ? 0.0 :
        event->key() == Qt::Key_End ? 1.0 :
        std::clamp(found->offset + (event->key() == Qt::Key_Left ? -step : step), 0.0, 1.0);
    if (callbacks_.preview_move) callbacks_.preview_move(selected_, offset);
    if (callbacks_.finish_move) callbacks_.finish_move();
    event->accept(); return;
  }
  QWidget::keyPressEvent(event);
}

QRectF GradientRampControl::ramp_rect() const {
return QRectF(10.0, 4.0, std::max(1.0, width() - 20.0), 32.0);
}

double GradientRampControl::x_for(double offset) const {
const auto ramp = ramp_rect(); return ramp.left() + std::clamp(offset, 0.0, 1.0) * ramp.width();
}

double GradientRampControl::offset_for(double x) const {
const auto ramp = ramp_rect();
return std::clamp((x - ramp.left()) / std::max(1.0, ramp.width()), 0.0, 1.0);
}

const core::GradientStop* GradientRampControl::hit_stop(QPointF point) const {
const auto ramp = ramp_rect();
for (auto stop = stops_.rbegin(); stop != stops_.rend(); ++stop) {
const double x = x_for(stop->offset);
// Include the ramp directly above the key. Endpoint keys otherwise lose
// clicks to ramp insertion because their visible marker sits below it.
const QRectF target{x - 10.0, ramp.top() - 2.0,
          20.0, ramp.height() + 31.0};
if (target.contains(point)) return &*stop;
}
return nullptr;
}

std::optional<QPointF> GradientRampControl::midpoint_center(std::size_t index) const {
  if (!callbacks_.preview_midpoint || index + 1 >= stops_.size()) return std::nullopt;
  // The section's shape belongs to the stop it arrives at.
  const auto& owner = stops_[index + 1];
  if (owner.interpolation == core::GradientStopInterpolation::sharp) return std::nullopt;
  const double left = x_for(stops_[index].offset), right = x_for(owner.offset);
  // Too narrow a section leaves no room between its stop markers.
  if (right - left < 26.0) return std::nullopt;
  const double x = std::clamp(left + owner.midpoint * (right - left), left + 11.0, right - 11.0);
  return QPointF{x, ramp_rect().bottom() + 6.0};
}

const core::GradientStop* GradientRampControl::hit_midpoint(QPointF point) const {
  for (std::size_t index = 0; index + 1 < stops_.size(); ++index) {
    const auto center = midpoint_center(index);
    if (center && std::abs(point.x() - center->x()) <= 6.0 && std::abs(point.y() - center->y()) <= 7.0)
      return &stops_[index + 1];
  }
  return nullptr;
}

core::Color GradientRampControl::sampled_color(double offset) const {
if (stops_.empty()) return {0.0, 0.0, 0.0, 0.0};
auto upper = std::ranges::find_if(stops_, [offset](const auto& stop) {
return stop.offset > offset;
});
if (upper == stops_.begin()) return upper->color;
if (upper == stops_.end()) return stops_.back().color;
const auto& right = *upper; const auto& left = *std::prev(upper);
const double span = right.offset - left.offset;
const double amount = span > 0.0 ? core::gradient_stop_blend(right, (offset - left.offset) / span) : 1.0;
return core::interpolate_gradient_color(left.color, right.color, amount, interpolation_, longest_hue_route_);
}

void GradientRampControl::setInterpolation(core::BlendColorSpace space, bool longest_hue_route) {
  if (interpolation_ == space && longest_hue_route_ == longest_hue_route) return;
  interpolation_ = space;
  longest_hue_route_ = longest_hue_route;
  update();
}

void GradientRampControl::update_accessibility() {
  setAccessibleDescription(QStringLiteral("%1 keys, selected %2")
      .arg(stops_.size()).arg(QString::fromStdString(selected_.text())));
}

QComboBox* gradient_stop_interpolation_combo(QWidget* parent) {
  auto* combo = new QComboBox(parent);
  const std::pair<core::GradientStopInterpolation, QString> choices[]{
      {core::GradientStopInterpolation::linear, QStringLiteral("Linear")},
      {core::GradientStopInterpolation::smooth, QStringLiteral("Smooth")},
      {core::GradientStopInterpolation::ease_in, QStringLiteral("Ease In")},
      {core::GradientStopInterpolation::ease_out, QStringLiteral("Ease Out")},
      {core::GradientStopInterpolation::sharp, QStringLiteral("Sharp")}};
  for (const auto& [value, label] : choices) combo->addItem(label, static_cast<int>(value));
  combo->setAccessibleName(QStringLiteral("Gradient stop interpolation"));
  return combo;
}

core::GradientStopInterpolation gradient_stop_interpolation_at(const QComboBox* combo, int index) {
  const auto data = combo->itemData(index);
  return data.isValid() ? static_cast<core::GradientStopInterpolation>(data.toInt())
                        : core::GradientStopInterpolation::linear;
}

ui::ScrubbableDoubleSpinBox* gradient_stop_midpoint_field(QWidget* parent) {
  auto* field = new ui::ScrubbableDoubleSpinBox(parent);
  field->setRange(core::kGradientMidpointMinimum * 100.0, core::kGradientMidpointMaximum * 100.0);
  field->setDecimals(1);
  field->setSuffix(QStringLiteral(" %"));
  field->setDefaultValue(50.0);
  field->setValue(50.0);
  field->setFieldLabel(QStringLiteral("Midpoint"));
  field->setAccessibleName(QStringLiteral("Gradient stop midpoint"));
  return field;
}

void show_gradient_stop_shape(QComboBox* interpolation, ui::ScrubbableDoubleSpinBox* midpoint,
                              const std::vector<core::GradientStop>& stops, const core::Uuid& selected, bool mixed) {
  const auto found = std::ranges::find(stops, selected, &core::GradientStop::id);
  // The first stop has no section arriving at it.
  bool section = false;
  if (found != stops.end())
    section = std::ranges::any_of(stops, [&](const core::GradientStop& other) {
      return other.id != found->id && (other.offset < found->offset ||
          (other.offset == found->offset && other.id.text() < found->id.text()));
    });
  const QSignalBlocker block_interpolation(interpolation);
  const QSignalBlocker block_midpoint(midpoint);
  const int index = found != stops.end() ? interpolation->findData(static_cast<int>(found->interpolation)) : 0;
  set_combo_mixed(*interpolation, mixed, index);
  set_numeric_mixed(*midpoint, mixed, found != stops.end() ? std::optional{found->midpoint * 100.0} : std::nullopt);
  interpolation->setEnabled(section);
  midpoint->setEnabled(section && found->interpolation != core::GradientStopInterpolation::sharp);
}

QComboBox* gradient_interpolation_combo(QWidget* parent) {
  auto* combo = new QComboBox(parent);
  for (std::size_t index = 0; index < core::kBlendColorSpaceLabels.size(); ++index) {
    const auto label = core::kBlendColorSpaceLabels[index];
    combo->addItem(QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size())), static_cast<int>(index));
  }
  combo->setAccessibleName(QStringLiteral("Gradient interpolation color space"));
  combo->setToolTip(QStringLiteral(
      "Color space the ramp blends stops in; OKLCH keeps midpoints vivid, sRGB matches legacy tools"));
  return combo;
}

namespace {
// Two-state gradient toggles describe their off and mixed states plus animation status.
void update_toggle_description(QToolButton* button) {
  const auto description = button->property(button->property("mixed").toBool()
      ? "mixedDescription" : "offDescription").toString();
  const auto composed = (description + QStringLiteral("\n") +
      button->property("animationStatusTip").toString()).trimmed();
  if (button->accessibleDescription() != composed) button->setAccessibleDescription(composed);
}

class GradientToggleButton final : public QToolButton {
public:
  using QToolButton::QToolButton;
protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::DynamicPropertyChange) {
      const auto& name = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
      if (name == "animationStatusTip") update_toggle_description(this);
    }
    if (event->type() == QEvent::ShortcutOverride) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
        event->accept();
        return true;
      }
    }
    return QToolButton::event(event);
  }
};

QToolButton* gradient_toggle_button(QWidget* parent, QString off, QString mixed) {
  auto* button = new GradientToggleButton(parent);
  button->setProperty("offDescription", std::move(off));
  button->setProperty("mixedDescription", std::move(mixed));
  button->setProperty("dynamicAnimationDescription", true);
  button->setCheckable(true);
  button->setFocusPolicy(Qt::StrongFocus);
  button->setFixedSize(30, 30);
  bind_property_default(button, false, [button = QPointer<QToolButton>(button)](bool value) {
    if (!button) return;
    button->setChecked(value);
    Q_EMIT button->clicked(value);
  });
  return button;
}
}  // namespace

QToolButton* gradient_hue_route_button(QWidget* parent) {
  auto* button = gradient_toggle_button(parent, QStringLiteral("Off uses the shortest hue route"),
      QStringLiteral("Mixed hue routes; activate to use the longest route"));
  show_gradient_hue_route(button, false);
  return button;
}

QToolButton* gradient_index_spacing_button(QWidget* parent) {
  auto* button = gradient_toggle_button(parent, QStringLiteral("Off uses Ends spacing"),
      QStringLiteral("Mixed Index spacing; activate to use Loop"));
  show_gradient_index_spacing(button, false);
  return button;
}

void show_gradient_hue_route(QToolButton* button, std::optional<bool> value) {
  const QSignalBlocker block(button);
  button->setChecked(value.value_or(false));
  button->setProperty("mixed", !value.has_value());
  set_icon_button(button, value ? u"rotate-cw" : u"minus",
      QStringLiteral("Longest hue route\nTravel the long way around the color wheel in OKLCH or CIELCH."), {18, 18});
  button->setAccessibleName(QStringLiteral("Longest hue route"));
  update_toggle_description(button);
}

void show_gradient_index_spacing(QToolButton* button, std::optional<bool> loop) {
  const QSignalBlocker block(button);
  button->setChecked(loop.value_or(false));
  button->setProperty("mixed", !loop.has_value());
  set_icon_button(button, !loop ? u"minus" : *loop ? u"repeat" : u"move-horizontal",
      QStringLiteral("Index spacing: Ends or Loop\nEnds puts the first and last members on the end colors. "
                     "Loop spaces members evenly around the ramp, so an Offset turn cycles seamlessly."), {18, 18});
  button->setAccessibleName(QStringLiteral("Index gradient loop spacing"));
  update_toggle_description(button);
}

}  // namespace vecto::ui::windows
