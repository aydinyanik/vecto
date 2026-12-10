#include "appearance_quick_control.hpp"

#include <QtGui/QFocusEvent>
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/gradient_color.hpp"

namespace vecto::ui::windows {

AppearanceToggle::AppearanceToggle(QString role, QWidget* parent)
  : QCheckBox(parent), role_(std::move(role)) {
  setTristate(true);
  setCursor(system_cursor(Qt::PointingHandCursor));
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName(role_ + QStringLiteral(" enabled"));
  setToolTip(QStringLiteral("Enable or disable the current ") + role_.toLower());
  bind_check_default(this, true);
}

bool AppearanceToggle::hitButton(const QPoint& position) const {
  return rect().contains(position);
}

void AppearanceToggle::nextCheckState() {
  setCheckState(checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
}

void AppearanceToggle::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const bool hover = underMouse();
  painter.setPen(Qt::NoPen);
  painter.setBrush(theme_color(QColor(hasFocus() ? QStringLiteral("#343631") : hover ? QStringLiteral("#20211F") : QStringLiteral("#191A18"))));
  // Round only the outer (left) corners, matching the group's outline: the right
  // side runs flush into the color swatch so toggle, swatch and settings read as
  // one grouped control. The rect extends past the right edge, where the widget
  // clip squares it off.
  const double radius = ui_corner_radius(7.0, this);
  painter.drawRoundedRect(QRectF(0.0, 0.0, width() + radius, height()), radius, radius);

  const QRectF indicator((width() - 15.0) * 0.5, (height() - 15.0) * 0.5, 15.0, 15.0);
  const QColor accent = theme_color(QColor(QStringLiteral("#E48A3A")));
  const QColor muted = theme_color(QColor(QStringLiteral("#62655F")));
  painter.setPen(QPen(control_border_color(checkState() == Qt::Unchecked ? muted : accent), hover ? 1.8 : 1.5));
  painter.setBrush(theme_color(QColor(QStringLiteral("#121310"))));
  painter.drawRoundedRect(indicator, ui_corner_radius(3.0, this), ui_corner_radius(3.0, this));
  if (checkState() == Qt::Checked) {
    painter.setPen(Qt::NoPen); painter.setBrush(accent);
    painter.drawRoundedRect(indicator.adjusted(4.0, 4.0, -4.0, -4.0),
                            ui_corner_radius(1.5, this), ui_corner_radius(1.5, this));
  } else if (checkState() == Qt::PartiallyChecked) {
    paint_mixed_checkbox_stripes(painter, indicator.toAlignedRect());
  }
}

AppearanceColorSampler::AppearanceColorSampler(bool circular, Callbacks callbacks, QWidget* parent)
  : QWidget(parent), circular_(circular), callbacks_(std::move(callbacks)) {
  setFocusPolicy(Qt::StrongFocus);
  setCursor(system_cursor(Qt::PointingHandCursor));
  // The swatch never has a box behind it: keep application or parent style sheets
  // (node cards, inspector rows, graphics proxies) from filling the sampler's rect.
  setStyleSheet(QStringLiteral("background:transparent;"));
  setToolTip(QStringLiteral("Click or press Enter/Space to pick; drag to sample the screen; Escape cancels."));
  update_accessibility();
  setDefaultValue(color_);
}

void AppearanceColorSampler::setDefaultValue(core::Color value) {
  default_color_ = value;
  bind_property_default(this, value, [self = QPointer<AppearanceColorSampler>(this)](core::Color next) {
    if (self) self->editValue(next);
  });
}

core::Color AppearanceColorSampler::defaultValue() const noexcept { return default_color_; }

void AppearanceColorSampler::editValue(core::Color value) {
  if (eyedropper_.pressed()) return;
  edit_color_value(*this, callbacks_, value);
}

void AppearanceColorSampler::cancelSampling() { eyedropper_.cancel(); }

void AppearanceColorSampler::setColor(core::Color value) { color_ = value; update_accessibility(); update(); }

core::Color AppearanceColorSampler::color() const noexcept { return color_; }

void AppearanceColorSampler::setMixedColor(bool mixed) {
  mixed_color_ = mixed;
  update_accessibility();
  update();
}

void AppearanceColorSampler::setEntryState(bool exists, bool enabled) {
  exists_ = exists; entry_enabled_ = enabled; update_accessibility(); update();
}

void AppearanceColorSampler::setGradient(std::vector<core::GradientStop> stops,
                                         core::BlendColorSpace interpolation, bool longest_hue_route) {
  if (stops_ == stops && interpolation_ == interpolation && longest_hue_route_ == longest_hue_route) return;
  stops_ = std::move(stops);
  interpolation_ = interpolation;
  longest_hue_route_ = longest_hue_route;
  update_accessibility(); update();
}

void AppearanceColorSampler::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  paintControl(painter, true);
}
void AppearanceColorSampler::paintControl(QPainter& painter, bool engaged) {
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF swatch = mixed_color_
      ? QRectF((width() - 36.0) * 0.5, (height() - 20.0) * 0.5, 36.0, 20.0)
      : QRectF((width() - 30.0) * 0.5, (height() - 30.0) * 0.5, 30.0, 30.0);
  const qreal swatch_radius = ui_corner_radius(7.0, this);
  QPainterPath shape;
  if (circular_ && !mixed_color_) shape.addEllipse(swatch);
  else shape.addRoundedRect(swatch, swatch_radius, swatch_radius);
  if (mixed_color_) {
    paint_mixed_color_swatch(painter, swatch.toAlignedRect(), qRound(swatch_radius));
  } else {
    paint_checkerboard(painter, shape, swatch.toAlignedRect(), 6, !exists_);
    painter.save(); painter.setClipPath(shape);
    const double opacity = !exists_ ? 0.0 : entry_enabled_ ? 1.0 : 0.45;
    if (stops_.size() >= 2) {
      painter.setOpacity(opacity);
      QLinearGradient ramp(swatch.topLeft(), swatch.topRight());
      for (const auto& stop : core::linearized_gradient_stops(stops_, 12, interpolation_, longest_hue_route_))
      ramp.setColorAt(std::clamp(stop.offset, 0.0, 1.0), qt_color(stop.color));
      painter.fillRect(swatch, ramp);
    } else {
      QColor authored = qt_color(color_);
      authored.setAlphaF(authored.alphaF() * opacity);
      painter.fillRect(swatch, authored);
    }
    painter.restore();
  }
  painter.setPen(QPen(control_border_color(theme_color(QColor(QStringLiteral("#454842")), this)), 1.0));
  painter.setBrush(Qt::NoBrush); painter.drawPath(shape);
  // No box behind the swatch in any state; keyboard focus rings the swatch itself, in a
  // neutral light tone (UI-008: no orange focus frames).
  if (engaged && keyboard_focus_ && hasFocus()) {
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#D7DBD3")), this), 1.5));
    const qreal ring_radius = circular_ && !mixed_color_ ? 0.0 : swatch_radius + 2.0;
    const QRectF ring = swatch.adjusted(-2.5, -2.5, 2.5, 2.5);
    if (circular_ && !mixed_color_) painter.drawEllipse(ring);
    else painter.drawRoundedRect(ring, ring_radius, ring_radius);
  }
  if (!exists_) {
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#777A74"))), 1.5));
    painter.drawLine(swatch.left() + 6.0, swatch.bottom() - 6.0,
                     swatch.right() - 6.0, swatch.top() + 6.0);
  }
  if (masked_) {
    const QRectF badge(swatch.right() - 9.0, swatch.bottom() - 9.0, 13.0, 13.0);
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#191A18"))), 1.0));
    painter.setBrush(theme_color(QColor(QStringLiteral("#E39B53"))));
    painter.drawEllipse(badge);
    painter.drawPixmap(badge.adjusted(2.0, 2.0, -2.0, -2.0).toAlignedRect(), ui_icon_pixmap(u"mask", QSize(9, 9),
        theme_color(QColor(QStringLiteral("#191A18"))).name().toLatin1(), devicePixelRatioF()));
  }
}

void AppearanceColorSampler::focusInEvent(QFocusEvent* event) {
  keyboard_focus_ = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
  QWidget::focusInEvent(event); update();
}

void AppearanceColorSampler::focusOutEvent(QFocusEvent* event) {
  keyboard_focus_ = false;
  QWidget::focusOutEvent(event); update();
}

void AppearanceColorSampler::mousePressEvent(QMouseEvent* event) {
  if (!eyedropper_.press(event)) QWidget::mousePressEvent(event);
}

void AppearanceColorSampler::mouseMoveEvent(QMouseEvent* event) { eyedropper_.move(event); }

void AppearanceColorSampler::mouseReleaseEvent(QMouseEvent* event) {
  if (!eyedropper_.release(event)) QWidget::mouseReleaseEvent(event);
}

void AppearanceColorSampler::keyPressEvent(QKeyEvent* event) {
  if (!eyedropper_.key(event)) QWidget::keyPressEvent(event);
}

void AppearanceColorSampler::update_accessibility() {
  const QString state = !exists_ ? QStringLiteral("missing")
      : entry_enabled_ ? QStringLiteral("enabled") : QStringLiteral("disabled");
  setAccessibleDescription((mixed_color_ ? QStringLiteral("Multiple color values")
      : state + QStringLiteral(", ") + (stops_.size() >= 2 ? QStringLiteral("gradient")
                                                           : QString::fromStdString(core::color_hex(color_)))) +
      QStringLiteral(". ") + toolTip());
}

void AppearanceColorSampler::apply_sample(core::Color sampled) {
  const auto next = application::with_sampled_rgb(color_, sampled);
  if (next == color_ && (!mixed_color_ || eyedropper_.previewed())) return;
  eyedropper_.mark_previewed();
  color_ = next; update_accessibility(); update();
  if (callbacks_.preview) callbacks_.preview(next);
}

AppearanceSettingsButton::AppearanceSettingsButton(QString role, StartDrag start_drag,
                                  QWidget* parent, bool chevron)
  : QAbstractButton(parent), role_(std::move(role)),
      start_drag_(std::move(start_drag)), chevron_(chevron) {
  setFocusPolicy(Qt::StrongFocus); setCursor(system_cursor(Qt::PointingHandCursor));
  setAccessibleDescription(QStringLiteral(
      "Click to open settings; drag to apply these settings to another object"));
}

void AppearanceSettingsButton::setColor(core::Color color) { color_ = color; update_text(); update(); }

void AppearanceSettingsButton::setSwatchName(QString name) {
  if (swatch_name_ == name) return;
  swatch_name_ = std::move(name); update_text(); update();
}

void AppearanceSettingsButton::setGradientLabel(QString label) {
  if (gradient_label_ == label) return;
  gradient_label_ = std::move(label); update_text(); update();
}

void AppearanceSettingsButton::setMixedColor(bool mixed) { mixed_color_ = mixed; update_text(); update(); }

void AppearanceSettingsButton::setEntryState(bool exists, bool enabled) {
  exists_ = exists; entry_enabled_ = enabled; update_text(); update();
}

void AppearanceSettingsButton::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    drag_start_ = event->position().toPoint();
    drag_armed_ = true;
    drag_consumed_ = false;
  }
  QAbstractButton::mousePressEvent(event);
}

void AppearanceSettingsButton::mouseMoveEvent(QMouseEvent* event) {
  if (drag_armed_ && event->buttons().testFlag(Qt::LeftButton) &&
      (event->position().toPoint() - drag_start_).manhattanLength() >=
          QApplication::startDragDistance()) {
    drag_armed_ = false;
    drag_consumed_ = true;
    setDown(false);
    if (start_drag_) start_drag_(*this);
    event->accept();
    return;
  }
  QAbstractButton::mouseMoveEvent(event);
}

void AppearanceSettingsButton::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && drag_consumed_) {
    drag_consumed_ = false;
    drag_armed_ = false;
    setDown(false);
    event->accept();
    return;
  }
  drag_armed_ = false;
  QAbstractButton::mouseReleaseEvent(event);
}

void AppearanceSettingsButton::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
  const QColor background = theme_color(QColor(hasFocus() ? QStringLiteral("#343631")
      : underMouse() ? QStringLiteral("#20211F") : QStringLiteral("#191A18")));
  if (chevron_) {
    // The chevron cell ends the grouped Fill/Stroke control: round only its outer
    // (right) corners. The rect starts left of the widget, where the clip squares it off.
    const double radius = ui_corner_radius(7.0, this);
    painter.setPen(Qt::NoPen);
    painter.setBrush(background);
    painter.drawRoundedRect(QRectF(-radius, 0.0, width() + radius, height()), radius, radius);
  } else {
    painter.fillRect(rect(), background);
  }
  const bool compact = chevron_ && width() < 98;
  if (!compact) {
    const int text_width = std::max(0, width() - (chevron_ ? 34 : 16));
    QFont label_font = font(); label_font.setPointSizeF(8.0); label_font.setBold(true);
    painter.setFont(label_font);
    painter.setPen(theme_color(QColor(entry_enabled_ ? QStringLiteral("#858882")
                                         : QStringLiteral("#62645F"))));
    painter.drawText(QRect(10, 5, text_width, 15), Qt::AlignLeft | Qt::AlignVCenter,
                     role_.toUpper());
    QFont value_font = font(); value_font.setPointSizeF(9.5); value_font.setBold(true);
    painter.setFont(value_font); painter.setPen(theme_color(QColor(QStringLiteral("#D8D9D4"))));
    painter.drawText(QRect(10, 20, text_width, 20), Qt::AlignLeft | Qt::AlignVCenter,
                     mixed_color_ ? QStringLiteral("Multiple colors")
                         : !exists_ ? QStringLiteral("None")
                         : !swatch_name_.isEmpty() ? swatch_name_
                         : !gradient_label_.isEmpty() ? gradient_label_
                                   : QString::fromStdString(core::color_hex(color_)));
  }
  if (chevron_) {
    const auto chevron = ui_icon(u"chevron-down", {16, 16}, "#858882", devicePixelRatioF());
    chevron.paint(&painter, QRect(width() - 23, height() / 2 - 8, 16, 16));
  }
}

void AppearanceSettingsButton::update_text() {
  const QString value = mixed_color_ ? QStringLiteral("Multiple colors")
      : !exists_ ? QStringLiteral("None")
      : !swatch_name_.isEmpty() && !gradient_label_.isEmpty() ? swatch_name_
      : !swatch_name_.isEmpty()
          ? QStringLiteral("%1 (%2)").arg(swatch_name_, QString::fromStdString(core::color_hex(color_)))
      : !gradient_label_.isEmpty() ? gradient_label_
          : QString::fromStdString(core::color_hex(color_));
  setAccessibleName(role_ + QStringLiteral(" settings, ") + value);
  setToolTip(role_ + QStringLiteral(" settings · ") + value +
             QStringLiteral(" · drag to apply to another object"));
}

AppearanceQuickControl::AppearanceQuickControl(QString role, bool circular_swatch, Callbacks callbacks,
                       QWidget* parent)
  : QWidget(parent), role_(std::move(role)), callbacks_(std::move(callbacks)) {
  setAccessibleName(role_ + QStringLiteral(" color"));
  setMinimumSize(112, 46);
  toggle_ = new AppearanceToggle(role_, this);
  toggle_->setObjectName(role_ + QStringLiteral("AppearanceEnabled"));
  // A gradient-mode entry opens its settings (stops and type) instead of the
  // solid-color picker, whose color the gradient does not use.
  auto color_callbacks = callbacks_.color;
  color_callbacks.open_picker = [this] {
    if (!gradient_) {
      if (callbacks_.color.open_picker) callbacks_.color.open_picker();
      return;
    }
    QTimer::singleShot(0, this, [this] {
      if (callbacks_.open_settings) callbacks_.open_settings();
    });
  };
  sampler_ = new AppearanceColorSampler(circular_swatch, std::move(color_callbacks), this);
  sampler_->setObjectName(role_ + QStringLiteral("AppearanceColorSampler"));
  sampler_->setAccessibleName(role_ + QStringLiteral(" color sampler"));
  color_tip_ = role_ + QStringLiteral(
      " color · click to pick, drag to sample canvas working color or external screen (assumed sRGB); "
      "Ctrl+Alt+drag onto another object's solid Fill or Stroke to link both colors");
  if(callbacks_.color.sample_settings_at) {
    sampler_->setAccessibleName(role_+QStringLiteral(" color and brush settings sampler"));
    color_tip_ = QStringLiteral("Click to pick a color. Drag onto a curve to copy its stroke color and brush settings; elsewhere, sample the screen color. Escape cancels.");
  }
  sampler_->setToolTip(color_tip_);
  settings_ = new AppearanceSettingsButton(
      role_, callbacks_.start_settings_drag, this);
  settings_->setObjectName(role_ + QStringLiteral("AppearanceSettings"));
  if (role_ == QStringLiteral("Stroke")) {
    sampler_->setDefaultValue(core::StrokeIntent{}.color);
    setColor(core::StrokeIntent{}.color);
  }
  link_ = new SwatchLinkBadge(this);
  link_->setObjectName(role_ + QStringLiteral("SwatchLinkBadge"));
  connect(toggle_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (updating_ || state == Qt::PartiallyChecked || !callbacks_.toggle_enabled) return;
    // Use the authoritative state transition rather than clicked(bool): the
    // custom tri-state painter can start from a missing entry, where platform
    // click bookkeeping is not consistently reported as checked.
    const bool checked = state == Qt::Checked;
    QTimer::singleShot(0, this, [this, checked] {
      if (callbacks_.toggle_enabled) callbacks_.toggle_enabled(checked);
    });
  });
  connect(settings_, &QAbstractButton::clicked, this, [this] {
    QTimer::singleShot(0, this, [this] {
      if (callbacks_.open_settings) callbacks_.open_settings();
    });
  });
}

void AppearanceQuickControl::setColor(core::Color color) {
  color_ = color; sampler_->setColor(color); settings_->setColor(color);
}

core::Color AppearanceQuickControl::color() const noexcept { return color_; }

QWidget& AppearanceQuickControl::colorAnchor() noexcept { return *sampler_; }

core::Color AppearanceQuickControl::defaultValue() const noexcept { return sampler_->defaultValue(); }

QWidget& AppearanceQuickControl::enabledAnchor() noexcept { return *toggle_; }

void AppearanceQuickControl::setCompactText(bool compact) {
  if (compact_text_ == compact) return;
  compact_text_ = compact;
  setMinimumSize(compact ? 98 : 112, 46);
  resizeEvent(nullptr); update();
}

void AppearanceQuickControl::setLeadingWidget(QWidget* widget) {
  leading_ = widget;
  widget->setParent(this);
  resizeEvent(nullptr);
}

void AppearanceQuickControl::setMixedColor(bool mixed) {
  setProperty("vectoMixedColor", mixed);
  sampler_->setMixedColor(mixed);
  settings_->setMixedColor(mixed);
}

void AppearanceQuickControl::refreshSwatchLink(const core::EditorServices& editor) {
  const auto& link = link_->refresh();
  if (link.state == SwatchLinkSummary::State::linked) {
    if (const auto value = core::sampled_swatch_color(editor.session.document(), link.swatch, editor.timeline.current_frame()))
      setColor(*value);
    setMixedColor(false);
  } else if (link.state == SwatchLinkSummary::State::mixed) {
    setMixedColor(true);
  }
  settings_->setSwatchName(link.state == SwatchLinkSummary::State::linked ? link.name : QString{});
  const auto tip = link.state == SwatchLinkSummary::State::mixed ? link.breakdown
      : link.state == SwatchLinkSummary::State::linked
          ? QStringLiteral("Linked to '%1' · edits affect %2 uses").arg(link.name).arg(link.uses)
          : role_ + QStringLiteral(" color · click to pick, drag to sample canvas working color or external screen (assumed sRGB); "
      "Ctrl+Alt+drag onto another object's solid Fill or Stroke to link both colors");
  if (!callbacks_.color.sample_settings_at) color_tip_ = tip;
  syncSamplerTip();
  resizeEvent(nullptr);
}

void AppearanceQuickControl::syncSamplerTip() {
  const QString tip = gradient_
      ? QStringLiteral("%1 gradient · click to edit its stops and type in the %1 settings; "
                       "set Type to Solid there to use a single color").arg(role_)
      : color_tip_;
  if (sampler_->toolTip() != tip) sampler_->setToolTip(tip);
}

void AppearanceQuickControl::setGradient(std::vector<core::GradientStop> stops, QString label,
                                         core::BlendColorSpace interpolation, bool longest_hue_route) {
  settings_->setGradientLabel(stops.empty() ? QString{} : std::move(label));
  sampler_->setGradient(std::move(stops), interpolation, longest_hue_route);
}

AppearanceGradientDisplay appearance_gradient_display(
    const core::EditorServices& editor, const core::Uuid& owner, const core::AppearanceEntry* entry) {
  using Type = core::FillMaterialType;
  const bool path = entry && entry->kind == core::AppearanceEntryKind::stroke;
  const bool gradient = entry && (path ? entry->path_length_material && entry->path_length_material->enabled
                                       : entry->material.type != Type::solid && entry->material.type != Type::unknown);
  if (!gradient || owner.empty()) return {};
  // The ramp blends in the entry's authored interpolation, linked or not.
  const auto interpolation = path ? entry->path_length_material->interpolation : entry->material.interpolation;
  const bool longest_hue_route = path ? entry->path_length_material->longest_hue_route
                                      : entry->material.longest_hue_route;
  const core::AnimationPropertyAddress field{owner, core::gradient_field_property(entry->id, path)};
  if (const auto* link = core::gradient_swatch_link(editor.session.document(), field))
    if (auto stops = core::sampled_gradient_swatch_stops(editor.session.document(), link->swatch, editor.timeline.current_frame()))
      return {true, std::move(*stops), QStringLiteral("Gradient"), interpolation, longest_hue_route};
  const auto* stops = core::gradient_field_stops(editor.session.displayed_document(), field);
  const auto type = entry->material.type;
  const auto label = path ? QStringLiteral("Along Path")
      : type == Type::linear_gradient ? QStringLiteral("Linear")
      : type == Type::radial_gradient ? QStringLiteral("Radial")
      : type == Type::conic_gradient ? QStringLiteral("Conic")
      : type == Type::diamond_gradient ? QStringLiteral("Diamond")
      : type == Type::sdf_gradient ? QStringLiteral("Shape")
      : type == Type::curvature ? QStringLiteral("Curvature")
      : type == Type::thickness ? QStringLiteral("Thickness")
      : type == Type::index_gradient ? QStringLiteral("Index") : QStringLiteral("Noise");
  return {true, stops ? *stops : std::vector<core::GradientStop>{}, label, interpolation, longest_hue_route};
}

void AppearanceQuickControl::showGradient(const core::EditorServices& editor, const core::Uuid& owner,
                                          const core::AppearanceEntry* entry) {
  auto display = appearance_gradient_display(editor, owner, entry);
  gradient_ = display.gradient;
  syncSamplerTip();
  setGradient(std::move(display.stops), std::move(display.label), display.interpolation,
              display.longest_hue_route);
}

void AppearanceQuickControl::setEntryState(bool exists, Qt::CheckState state) {
  updating_ = true; exists_ = exists; toggle_->setCheckState(state); updating_ = false;
  const bool enabled = state == Qt::Checked;
  sampler_->setEntryState(exists, enabled); settings_->setEntryState(exists, enabled);
}

void AppearanceQuickControl::resizeEvent(QResizeEvent* event) {
  if (event) QWidget::resizeEvent(event);
  const int gutter = leading_ && !leading_->isHidden() ? 20 : 0;
  if (leading_) leading_->setGeometry(0, (height()-21)/2, 17, 21);
  const int toggle_width = compact_text_ ? 24 : 38;
  const int sampler_width = 48;
  toggle_->setGeometry(gutter, 0, toggle_width, height());
  // The color key marking starts at the swatch: the Enabled toggle has its own key.
  if (property("animationSurfaceLeft").toInt() != gutter + toggle_width)
    setProperty("animationSurfaceLeft", gutter + toggle_width);
  sampler_->setGeometry(gutter + toggle_width, 0, sampler_width, height());
  settings_->setGeometry(gutter + toggle_width + sampler_width, 0,
                         std::max(26, width() - gutter - toggle_width - sampler_width), height());
  // The chain badge sits before the settings chevron and stays above it.
  link_->move(width() - 46, (height() - link_->height()) / 2);
  link_->raise();
}

void AppearanceQuickControl::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(control_border_color(theme_color(QColor(QStringLiteral("#3A3A3A")))), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), ui_corner_radius(7, this), ui_corner_radius(7, this));
  painter.setPen(control_border_color(theme_color(QColor(QStringLiteral("#30322E")))));
  const int toggle_edge = compact_text_ ? 24 : 38, sampler_edge = toggle_edge + 48;
  painter.drawLine(toggle_edge, 4, toggle_edge, height() - 5); painter.drawLine(sampler_edge, 4, sampler_edge, height() - 5);
}

}  // namespace vecto::ui::windows
