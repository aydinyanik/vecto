#include "compact_appearance_color_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QStyleOptionToolButton>

namespace vecto::ui::windows {

CompactAppearanceColorControl::CompactAppearanceColorControl(QString role, bool circular,
                              AppearanceColorSampler::Callbacks callbacks,
                              QWidget* parent,
                              core::Color default_value, bool toolbar_label)
  : QWidget(parent), role_(std::move(role)), callbacks_(std::move(callbacks)) {
  const int control_height = toolbar_label ? 46 : 34;
  setFixedHeight(control_height);
  // No box behind the swatch: the application sheet's QWidget background must not fill
  // this control (node cards, embedded proxies, rendered probes). The Hex button keeps
  // its own sheet, which takes precedence over this cascaded rule.
  setStyleSheet(QStringLiteral("background:transparent;"));
  auto wrapped = callbacks_;
  wrapped.begin_sampling = [this] {
    if (select_target_) select_target_();
    return callbacks_.begin_sampling && callbacks_.begin_sampling();
  };
  wrapped.preview = [this](core::Color color) {
    if (sample_preview_) sample_preview_(color);
    else if (callbacks_.preview) callbacks_.preview(color);
  };
  wrapped.commit = [this] { if (callbacks_.commit) callbacks_.commit(); };
  wrapped.cancel = [this] { if (callbacks_.cancel) callbacks_.cancel(); };
  wrapped.open_picker = [this] {
    if (select_target_) select_target_();
    if (gradient_shown_ && open_gradient_) open_gradient_();
    else queuePicker();
  };
  sampler_ = new AppearanceColorSampler(circular, wrapped, this);
  sampler_->setObjectName(role_ + QStringLiteral("PopoverColorSamplerSwatch"));
  sampler_->setFixedSize(toolbar_label ? 34 : 42, toolbar_label ? control_height - 4 : control_height);
  sampler_->setAccessibleName(role_ + QStringLiteral(" color sampler"));
  if (toolbar_label) {
    toolbar_label_ = new AppearanceSettingsButton(role_, {}, this, false);
    toolbar_label_->setMinimumWidth(76);
    toolbar_label_->setAccessibleDescription(QStringLiteral("Click to open the color picker"));
    hex_ = toolbar_label_;
  } else {
    auto* button = new QToolButton(this);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    hex_ = button;
  }
  hex_->setObjectName(role_ + QStringLiteral("PopoverColorHex"));
  hex_->setCursor(system_cursor(Qt::PointingHandCursor));
  hex_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  hex_->setFixedHeight(toolbar_label ? control_height - 4 : control_height);
  hex_->setStyleSheet(QStringLiteral(
      "QToolButton{background:#191A18;color:#CCCCCC;border:1px solid #3A3A3A;"
      "border-radius:5px;padding:4px 8px;}"
      "QToolButton:hover{background:#30302D;border-color:#555650;color:#FFFFFF;}"
      "QToolButton:pressed{background:#3B3027;}"
      "QToolButton:disabled{background:#1D1E1C;color:#666866;"
      "border-color:#2B2C29;}"));
  connect(hex_, &QAbstractButton::clicked, this, [this] {
    if (select_target_) { select_target_(); hex_->setChecked(target_active_); }
    else queuePicker();
  });
  auto* layout = new QHBoxLayout(this);
  const int margin = toolbar_label ? 2 : 0;
  layout->setContentsMargins(margin, margin, margin, margin); layout->setSpacing(1);
  link_ = new SwatchLinkBadge(this);
  link_->setObjectName(role_ + QStringLiteral("SwatchLinkBadge"));
  layout->addWidget(sampler_); layout->addWidget(hex_, 1); layout->addWidget(link_);
  setColor(default_value);
  setDefaultValue(default_value);
}

CompactAppearanceColorControl::~CompactAppearanceColorControl() { delete picker_; }
void CompactAppearanceColorControl::paintControl(QPainter& painter) {
  layout()->setGeometry(rect());
  painter.save(); painter.translate(sampler_->pos()); sampler_->paintControl(painter); painter.restore();
  QStyleOptionToolButton option; option.initFrom(hex_);
  option.rect = hex_->rect(); option.text = hex_->text(); option.toolButtonStyle = Qt::ToolButtonTextOnly;
  option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
  painter.save(); painter.translate(hex_->pos()); painter.setFont(hex_->font());
  hex_->style()->drawComplexControl(QStyle::CC_ToolButton, &option, &painter, hex_); painter.restore();
}

ColorPickerPopover& CompactAppearanceColorControl::picker() {
  if (picker_) return *picker_;
  // Keep the picker owned by the application window rather than the
  // Appearance Qt::Popup. Otherwise hiding the parent popup also hides the
  // newly opened picker.
  picker_ = new ColorPickerPopover({callbacks_.begin_sampling,
      [this](core::Color color) {
        if (sample_preview_) sample_preview_(color);
        else if (callbacks_.preview) callbacks_.preview(color);
      },
      [this] { if (callbacks_.commit) callbacks_.commit(); },
      [this] { if (callbacks_.cancel) callbacks_.cancel(); }}, nullptr);
  picker_->setDefaultValue(default_color_);
  picker_->setStableSamplingSource(stable_sampling_);
  if (effect_inputs_) picker_->setEffectInputSampling(effect_inputs_);
  if (swatch_hooks_) picker_->setSwatchHooks(*swatch_hooks_);
  if (bind_picker_keys_) bind_picker_keys_();
  return *picker_;
}

void CompactAppearanceColorControl::setSwatchHooks(ColorPickerPopover::SwatchHooks hooks) {
  swatch_hooks_ = std::move(hooks);
  if (picker_) picker_->setSwatchHooks(*swatch_hooks_);
}

void CompactAppearanceColorControl::setTargetSelection(std::function<void()> select) {
  select_target_ = std::move(select);
  hex_->setCheckable(static_cast<bool>(select_target_));
  hex_->setAccessibleDescription(QStringLiteral("Select %1 for editing in the Color panel").arg(role_));
}

void CompactAppearanceColorControl::setTargetActive(bool active) {
  target_active_ = active;
  hex_->setChecked(active);
  setProperty("colorTargetActive", active);
  update();
}

void CompactAppearanceColorControl::paintEvent(QPaintEvent* event) {
  QWidget::paintEvent(event);
  if (!select_target_) return;
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(control_border_color(theme_color(QColor(target_active_ ? "#FF962D" : "#3A3A3A"))), 1));
  painter.setBrush(Qt::NoBrush);
  const qreal radius = ui_corner_radius(5, this);
  painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), radius, radius);
}

void CompactAppearanceColorControl::cancelEditing() {
  exposure_.clear();
  ++picker_generation_;
  picker_open_ = false; owner_popup_.clear();
  sampler_->cancelSampling();
  if (picker_) picker_->cancelEditing();
}

void CompactAppearanceColorControl::configureAnimation(core::EditorServices& editor,AnimationKeyButton::AddressProvider addresses,
    std::function<void()> changed,std::function<void(QString)> failed, ColorPickerEditing editing) {
  configureExposure(editor, addresses, changed, failed, std::move(editing));
  auto* key=animation_.leading(editor,this,{.animatable=true,.label=role_+QStringLiteral(" Color"),
      .addresses=addresses},std::move(changed),std::move(failed),this);
  if(toolbar_label_) key->setFeedbackWidget(sampler_);
  refresh_animation_=[this,&editor,addresses=std::move(addresses)] {
    std::optional<core::Color> first; bool mixed{};
    for(const auto& address:addresses()) {
      const auto color=colorValue(editor,address);
      if(!color) continue;
      if(first && *first!=*color) mixed=true;
      if(!first) first=*color;
    }
    setMixedColor(mixed);
    animation_.refresh();
  };
  refresh_animation_();
}

void CompactAppearanceColorControl::configureExposure(core::EditorServices& editor, AnimationKeyButton::AddressProvider addresses,
    std::function<void()> previewed, std::function<void(QString)> failed, ColorPickerEditing editing) {
  color_value_ = editing.value;
  editor_ = &editor;
  link_->configure(editor, addresses, previewed, failed);
  link_->attachFieldMenu(sampler_); link_->attachFieldMenu(hex_); link_->attachFieldDrop(this);
  picker_keys_.reset();
  bind_picker_keys_ = [this, &editor, addresses, previewed, failed, editing] {
    picker_keys_ = std::make_unique<ColorPickerAnimationBindings>(editor, *picker_,
        role_ + QStringLiteral(" Color"), addresses, previewed, failed, editing);
    picker_keys_->refresh();
  };
  if (picker_) bind_picker_keys_();
  exposure_started_ = [this, &editor, addresses, begin = editing.begin_exposure] {
    if (begin) begin(); else exposure_.begin(editor, addresses());
  };
  refresh_exposure_color_ = [this, &editor, addresses] {
    std::optional<core::Color> first; bool mixed{};
    for (const auto& address : addresses()) {
      const auto value = colorValue(editor,address);
      if (!value) continue;
      if (first && *first != *value) mixed = true;
      if (!first) first = value;
    }
    if (first) setColor(*first);
    setMixedColor(mixed);
    if (picker_keys_) picker_keys_->refresh();
  };
  preview_exposure_ = [this, &editor, previewed, failed, preview = editing.preview_exposure](double stops) {
    if (preview) { if (!preview(stops)) return false; }
    else {
      const auto result = exposure_.preview(editor, stops);
      if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return false; }
    }
    refresh_exposure_color_();
    if (previewed) previewed();
    return true;
  };
}

void CompactAppearanceColorControl::setColor(core::Color color) {
  color_ = color;
  refreshLink();
  sampler_->setColor(color_);
  updateHexText();
  if(refresh_animation_) refresh_animation_();
}

void CompactAppearanceColorControl::refreshLink() {
  if (!link_->configured()) return;
  const auto& link = link_->refresh();
  link_mixed_ = link.state == SwatchLinkSummary::State::mixed;
  if (link.state == SwatchLinkSummary::State::linked)
    if (const auto value = core::sampled_swatch_color(editor_->session.document(), link.swatch, editor_->timeline.current_frame()))
      color_ = *value;
}

void CompactAppearanceColorControl::updateHexText() {
  const auto& link = link_->summary();
  const auto hex = QString::fromStdString(core::color_hex(color_));
  const bool mixed = mixed_color_ || link_mixed_;
  const bool linked = link.state == SwatchLinkSummary::State::linked;
  if (toolbar_label_) {
    toolbar_label_->setColor(color_);
    toolbar_label_->setMixedColor(mixed);
    toolbar_label_->setSwatchName(linked ? link.name : QString{});
    toolbar_label_->setGradientLabel(gradient_label_);
  }
  hex_->setText(mixed ? QStringLiteral("—")
      : linked ? link.name
      : gradient_shown_ ? gradient_label_ : hex);
  hex_->setAccessibleName(role_ + QStringLiteral(" color ") + hex_->text());
  hex_->setAccessibleDescription(mixed ? QStringLiteral("Multiple color values") : QString{});
  const auto tip = link_mixed_ ? link.breakdown
      : linked
          ? QStringLiteral("%1 · linked to '%2' · edits affect %3 uses").arg(hex, link.name).arg(link.uses)
          : QString{};
  if (hex_->toolTip() != tip) hex_->setToolTip(tip);
  const auto sampler_tip = gradient_shown_ && open_gradient_ && !link_mixed_
      ? QStringLiteral("%1 gradient · click to edit its keys on the Gradient page").arg(role_)
      : tip;
  if (sampler_->toolTip() != sampler_tip) sampler_->setToolTip(sampler_tip);
}

void CompactAppearanceColorControl::setGradient(std::vector<core::GradientStop> stops, QString label,
                                                core::BlendColorSpace interpolation, bool longest_hue_route) {
  const bool shown = !stops.empty();
  if (!shown) label.clear();
  if (gradient_shown_ == shown && gradient_label_ == label) {
    sampler_->setGradient(std::move(stops), interpolation, longest_hue_route);
    return;
  }
  gradient_shown_ = shown;
  gradient_label_ = std::move(label);
  sampler_->setGradient(std::move(stops), interpolation, longest_hue_route);
  updateHexText();
}

core::Color CompactAppearanceColorControl::color() const noexcept { return color_; }

void CompactAppearanceColorControl::setDefaultValue(core::Color value) {
  default_color_ = value;
  if (picker_) picker_->setDefaultValue(value);
  const auto submit = [self = QPointer<CompactAppearanceColorControl>(this)](core::Color next) {
    if (self) self->editValue(next);
  };
  bind_property_default(this, value, submit);
  bind_property_default(sampler_, value, submit);
  bind_property_default(hex_, value, submit);
}

core::Color CompactAppearanceColorControl::defaultValue() const noexcept { return default_color_; }

void CompactAppearanceColorControl::editValue(core::Color value) {
  edit_color_value(*this, callbacks_, value);
}

void CompactAppearanceColorControl::setSamplePreview(std::function<void(core::Color)> preview) {
  sample_preview_ = std::move(preview);
}

void CompactAppearanceColorControl::setPickerSamplingCallbacks(std::function<void()> started, std::function<void()> cancelled) {
  picker_sampling_started_ = std::move(started);
  picker_sampling_cancelled_ = std::move(cancelled);
}

void CompactAppearanceColorControl::setStableSamplingSource(bool enabled) {
  sampler_->setStableSamplingSource(enabled);
  stable_sampling_ = enabled;
  if (picker_) picker_->setStableSamplingSource(enabled);
}
void CompactAppearanceColorControl::setEffectInputSampling(EffectInputProvider effects) {
  sampler_->setEffectInputSampling(effects);
  effect_inputs_ = std::move(effects);
  if (picker_) picker_->setEffectInputSampling(effect_inputs_);
}

void CompactAppearanceColorControl::setMixedColor(bool mixed) {
  mixed_color_ = mixed;
  // Mixed link states (different swatches, or linked plus local) show the
  // standard mixed checker and "—"; the tooltip gives the breakdown.
  if (picker_) picker_->setMixedColor(mixed || link_mixed_);
  sampler_->setMixedColor(mixed || link_mixed_);
  updateHexText();
}

void CompactAppearanceColorControl::setEntryState(bool exists, bool enabled) {
  sampler_->setEntryState(exists, enabled);
  if (toolbar_label_) toolbar_label_->setEntryState(exists, enabled);
  hex_->setEnabled(exists);
}

std::optional<core::Color> CompactAppearanceColorControl::colorValue(core::EditorServices& editor, const core::AnimationPropertyAddress& address) const {
  return color_value_ ? color_value_(address) : displayed_color_value(editor, address);
}

void CompactAppearanceColorControl::queuePicker() {
  const auto generation = picker_generation_;
  QTimer::singleShot(0, this, [this, generation] {
    if (generation == picker_generation_ && isVisible() && isEnabled()) openPicker();
  });
}

void CompactAppearanceColorControl::openPicker() {
  if (refresh_exposure_color_) refresh_exposure_color_();
  owner_popup_.clear();
  for (QWidget* candidate = parentWidget(); candidate; candidate = candidate->parentWidget()) {
    if (candidate->objectName() == QStringLiteral("AppearanceSettingsPopover")) {
      owner_popup_ = candidate;
      break;
    }
  }
  if (owner_popup_) owner_popup_->hide();
  picker_open_ = true;
  picker().setMixedColor(mixed_color_ || link_mixed_);
  picker_->showBelow(*this, color_,
      {callbacks_.begin_sampling,
       [this](core::Color color) {
         setMixedColor(false);
         if (callbacks_.preview) callbacks_.preview(color);
          if (picker_keys_) picker_keys_->refresh();
       },
       [this] {
         exposure_.clear();
         picker_->rememberColor(color_);
         if (callbacks_.commit) callbacks_.commit();
         restoreOwnerPopup();
       },
       [this] {
         exposure_.clear();
         if (callbacks_.cancel) callbacks_.cancel();
         restoreOwnerPopup();
       },
       [this] {
         exposure_start_ = color_;
         if (exposure_started_) exposure_started_();
       },
       [this](double stops) {
         if (preview_exposure_) return preview_exposure_(stops);
         const auto next = core::exposed_color(exposure_start_, stops);
         if (!next || !callbacks_.preview) return false;
         callbacks_.preview(*next);
         return true;
        },
        [this](core::Color color) {
           if (sample_preview_) sample_preview_(color);
           else if (callbacks_.preview) callbacks_.preview(color);
           if (picker_keys_) picker_keys_->refresh();
         }, picker_sampling_started_, picker_sampling_cancelled_}, role_, true);
  if (!picker_->isVisible()) restoreOwnerPopup();
}

void CompactAppearanceColorControl::restoreOwnerPopup() {
  if (!picker_open_) return;
  picker_open_ = false;
  const QPointer<QWidget> popup = owner_popup_;
  owner_popup_.clear();
  if (popup) QTimer::singleShot(0, popup, [popup] {
    if (popup) { popup->show(); popup->raise(); }
  });
}

void CompactAppearanceColorControl::setHexVisible(bool visible) {
  hex_->setVisible(visible);
  if (visible) setMaximumWidth(QWIDGETSIZE_MAX);
  else setFixedWidth(sampler_->width());
}

}  // namespace vecto::ui::windows
