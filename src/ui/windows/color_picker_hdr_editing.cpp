#include "color_picker_widgets.hpp"
#include <QtCore/QScopedValueRollback>
#include <initializer_list>

namespace vecto::ui::windows {
namespace {
core::Color coordinate_source(core::Color color) {
  color.alpha = 1.0;
  return color;
}

// Tolerance is only used while the owner acknowledges a known local submission.
// Outside that synchronous scope even a tiny external color edit must reconcile.
bool acknowledges(core::Color actual, core::Color submitted) {
  if (actual == submitted) return true;
  actual = core::color_in_space(actual, core::ColorSpace::linear_srgb);
  submitted = core::color_in_space(submitted, core::ColorSpace::linear_srgb);
  // Component-track sampling passes through OKLCH matrices, whose error in a
  // small RGB channel scales with the whole vector rather than that channel.
  const double tolerance = 1e-6 * std::max({1.0, std::abs(actual.red), std::abs(actual.green),
      std::abs(actual.blue), std::abs(submitted.red), std::abs(submitted.green), std::abs(submitted.blue)});
  const auto close = [tolerance](double a, double b) { return std::abs(a - b) <= tolerance; };
  return close(actual.red, submitted.red) && close(actual.green, submitted.green) &&
      close(actual.blue, submitted.blue) && actual.alpha == submitted.alpha;
}
}  // namespace

void ColorPickerPopover::remember_coordinates() {
  auto& saved = model_coordinates_[static_cast<std::size_t>(model_)];
  saved = {coordinate_source(color_), channels_};
  if (model_ == application::ColorModel::oklch) oklch_hue_ = channels_.values[2];
  else if (model_ == application::ColorModel::hwb || model_ == application::ColorModel::hsl ||
           model_ == application::ColorModel::hsv) rgb_hue_ = channels_.values[0];
}

void ColorPickerPopover::publish_color(bool sampled) {
  remember_coordinates();
  const QScopedValueRollback<std::optional<core::Color>> pending(pending_color_, color_);
  if (sampled && callbacks_.preview_sample) callbacks_.preview_sample(color_);
  else if (callbacks_.preview) callbacks_.preview(color_);
}

void ColorPickerPopover::refreshAnimatedColor(core::Color color, bool reset_coordinates) {
  if (!active_ || refreshing_) return;
  const auto previous = coordinate_source(color_);
  const bool retain = !reset_coordinates && (color == color_ ||
      (pending_color_ && acknowledges(color, *pending_color_)));
  color_ = color;  // Always retain the owner's exact accepted value and tag.
  if (reset_coordinates) { model_coordinates_ = {}; rgb_hue_ = oklch_hue_ = 0.0; }
  if (retain) {
    for (auto& saved : model_coordinates_) if (saved.source == previous)
      saved.source = coordinate_source(color_);
    channels_.alpha = color_.alpha;
    remember_coordinates();
  } else rebase_graphical_color();
  refresh_controls();
}

core::ColorSpace ColorPickerPopover::graphical_linear_space() const noexcept {
  return core::profile_color_space(profile_, true);
}

void ColorPickerPopover::rebase_graphical_color(bool retain_coordinates) {
  const auto linear = core::color_in_space(color_, graphical_linear_space());
  graphical_offset_ = std::min({0.0, linear.red, linear.green, linear.blue});
  graphical_factor_ = std::max({1.0, linear.red, linear.green, linear.blue}) - graphical_offset_;
  graphical_supported_ = core::valid_color(linear) && std::isfinite(graphical_factor_) && graphical_factor_ > 0.0;
  if (!graphical_supported_) { graphical_offset_ = 0.0; graphical_factor_ = 1.0; }
  for (auto& saved : model_coordinates_) saved.source.reset();
  if (retain_coordinates) remember_coordinates();
  else update_graphical_channels();
}

void ColorPickerPopover::update_graphical_channels() {
  reset_slider_ranges_.fill(true);
  const auto& saved = model_coordinates_[static_cast<std::size_t>(model_)];
  if (saved.source == coordinate_source(color_) && saved.channels) {
    channels_ = *saved.channels; channels_.alpha = color_.alpha;
    return;
  }
  // Perceptual and ink coordinates are absolute, independent of the relative
  // RGB chart and of whether the owner provides component animation commands.
  if (model_ == application::ColorModel::lab || model_ == application::ColorModel::cmyk ||
      model_ == application::ColorModel::oklch) {
    channels_ = application::color_channels(color_, model_, profile_);
  } else {
    auto editing = core::color_in_space(color_, graphical_linear_space());
    if (graphical_supported_) {
      editing.red = (editing.red - graphical_offset_) / graphical_factor_;
      editing.green = (editing.green - graphical_offset_) / graphical_factor_;
      editing.blue = (editing.blue - graphical_offset_) / graphical_factor_;
    } else editing.red = editing.green = editing.blue = 0.0;
    channels_ = application::color_channels(editing, model_, profile_);
  }
  constexpr double epsilon = 1e-7;
  auto& values = channels_.values;
  const double hue = saved.channels ? saved.channels->values[0] : rgb_hue_;
  if (model_ == application::ColorModel::hwb && values[1] + values[2] >= 100.0 - epsilon)
    values[0] = hue;
  if (model_ == application::ColorModel::hsv || model_ == application::ColorModel::hsl) {
    const bool endpoint = values[2] <= epsilon ||
        (model_ == application::ColorModel::hsl && values[2] >= 100.0 - epsilon);
    if (values[1] <= epsilon || endpoint) values[0] = hue;
    if (endpoint && saved.channels) values[1] = saved.channels->values[1];
  }
  if (model_ == application::ColorModel::oklch && values[1] < 1e-6)
    values[2] = saved.channels ? saved.channels->values[2] : oklch_hue_;
  remember_coordinates();
}

void ColorPickerPopover::apply_alpha(double alpha) {
  if (preview_component_) { apply_component(core::ColorAnimationComponent::alpha, alpha); return; }
  finish_exposure();
  auto next = color_;
  next.alpha = alpha;
  if (!core::valid_color(next)) return;
  color_ = next;
  mixed_color_ = false;
  channels_.alpha = alpha;
  refresh_controls();
  publish_color();
}

void ColorPickerPopover::apply_component(core::ColorAnimationComponent component, double value) {
  finish_exposure();
  const auto previous = color_;
  const auto previous_coordinates = model_coordinates_[static_cast<std::size_t>(model_)];
  if (component == core::ColorAnimationComponent::alpha) channels_.alpha = value;
  else for (std::size_t i = 0; i < 3; ++i) if (component == core::kColorAnimationComponents[i])
    channels_.values[i] = value * (i == 0 ? 100.0 : 1.0);
  color_ = core::color_with_component(color_, component, value);
  remember_coordinates();
  const QScopedValueRollback<std::optional<core::Color>> pending(pending_color_, color_);
  if (const auto accepted = preview_component_(component, value)) {
    refreshAnimatedColor(*accepted);
    if (component != core::ColorAnimationComponent::alpha) rebase_graphical_color(true);
  } else {
    color_ = previous; model_coordinates_[static_cast<std::size_t>(model_)] = previous_coordinates;
    rebase_graphical_color(); refresh_controls();
  }
}

void ColorPickerPopover::apply_rgb_component(std::size_t channel, double value) {
  auto next = core::color_in_space(color_, rgb_encoding_);
  const double component = value / (rgba_normalized_ ? 1.0 : 255.0);
  const double linear = core::color_in_space({component, component, component, 1.0, rgb_encoding_},
                                             core::profile_color_space(profile_, true)).red;
  if (!std::isfinite(linear) || std::abs(linear) > 65504.0) {
    show_clipboard_error(*rgba_[channel], QStringLiteral("RGB edits require finite scene-linear components within ±65504."));
    refresh_controls();
    return;
  }
  if (channel == 0) next.red = component;
  else if (channel == 1) next.green = component;
  else next.blue = component;
  if (core::valid_color(next)) apply_color(next);
}

void ColorPickerPopover::apply_channels() {
  if (model_ == application::ColorModel::lab || model_ == application::ColorModel::cmyk) {
    apply_lab_channels(); return;
  }
  const bool absolute = model_ == application::ColorModel::oklch;
  if (!absolute && !graphical_supported_) return;
  finish_exposure();
  auto next = core::color_in_space(application::color_from_channels(channels_, model_, profile_),
                                  graphical_linear_space());
  if (!absolute) {
    next.red = next.red * graphical_factor_ + graphical_offset_;
    next.green = next.green * graphical_factor_ + graphical_offset_;
    next.blue = next.blue * graphical_factor_ + graphical_offset_;
  }
  next.alpha = color_.alpha;
  if (!core::valid_color(next) || std::max({std::abs(next.red), std::abs(next.green),
                                          std::abs(next.blue)}) > 65504.0) {
    show_clipboard_error(*values_[0], QStringLiteral("Color edits require finite scene-linear components within ±65504."));
    update_graphical_channels(); refresh_controls(); return;
  }
  // Keep the color's own RGB tag inside the editing profile; otherwise (including
  // Lab and CMYK) the edited numbers are the profile values the controls presented.
  color_ = core::color_in_space(next, !core::color_space_lab(color_.space) && !core::color_space_cmyk(color_.space) &&
      core::color_space_profile(color_.space) == profile_
      ? color_.space : core::profile_color_space(profile_, false));
  mixed_color_ = false;
  if (absolute) rebase_graphical_color(true);
  refresh_controls();
  publish_color();
}

// ICC-007/008: Lab and CMYK edits store the entered L*a*b* or ink numbers, tagged
// with that encoding, within the same finite F16 working range as other edits.
void ColorPickerPopover::apply_lab_channels() {
  finish_exposure();
  auto next = application::color_from_channels(channels_, model_, profile_);
  next.alpha = color_.alpha;
  const auto linear = core::color_in_space(next, core::ColorSpace::linear_srgb);
  if (!core::valid_color(linear) || std::max({std::abs(linear.red), std::abs(linear.green),
                                              std::abs(linear.blue)}) > 65504.0) {
    show_clipboard_error(*values_[0], QStringLiteral("%1 edits require finite scene-linear components within ±65504.")
        .arg(QString::fromLatin1(application::color_model_name(model_).data())));
    update_graphical_channels();
    refresh_controls();
    return;
  }
  color_ = next;
  mixed_color_ = false;
  rebase_graphical_color();
  refresh_controls();
  publish_color();
}

void ColorPickerPopover::preview_exposure(double stops) {
  if (!exposure_active_) {
    exposure_active_ = true;
    exposure_start_ = color_;
    accepted_stops_ = 0.0;
    if (callbacks_.exposure_started) callbacks_.exposure_started();
  }
  const auto next = core::exposed_color(exposure_start_, stops);
  if (!next || (callbacks_.preview_exposure && !callbacks_.preview_exposure(stops))) {
    const QSignalBlocker blocked(exposure_);
    exposure_->setValue(accepted_stops_);
    show_clipboard_error(*exposure_, QStringLiteral("Color exposure rejected: every target must remain within the finite F16 working range (±65504 linear RGB)."));
    return;
  }
  accepted_stops_ = stops;
  color_ = *next;
  rebase_graphical_color();
  refresh_controls();
  // Production multi-edit adapters already submitted each target independently.
  if (!callbacks_.preview_exposure) publish_color();
}

void ColorPickerPopover::finish_exposure() {
  exposure_active_ = false;
  accepted_stops_ = 0.0;
  if (exposure_) {
    const QSignalBlocker blocked(exposure_);
    exposure_->setValue(0.0);
  }
}

std::array<double, 4> ColorPickerPopover::components(core::Color color) {
  return {color.red, color.green, color.blue, color.alpha};
}

core::Color ColorPickerPopover::sdr_color() const {
  auto color = core::color_in_space(color_, core::ColorSpace::srgb);
  color.red = std::clamp(color.red, 0.0, 1.0);
  color.green = std::clamp(color.green, 0.0, 1.0);
  color.blue = std::clamp(color.blue, 0.0, 1.0);
  return color;
}

void ColorPickerPopover::configure_rgb_field(CompactScrubbableSpinBox& field, std::size_t channel,
                         double value, double scale) {
  if (field.typingActive()) return;
  const bool alpha = channel == 3;
  const auto encoded_limit = [this](double linear) {
    return core::color_in_space({linear, linear, linear, 1.0, core::profile_color_space(profile_, true)},
                                rgb_encoding_).red;
  };
  const double low = alpha ? 0.0 : encoded_limit(-65504.0);
  const double high = alpha ? 1.0 : encoded_limit(65504.0);
  // Valid incoming intent outside the edit range is displayed without rewriting
  // it. Newly edited components are checked at the submission boundary.
  field.setRange(std::min(low * scale, value), std::max(high * scale, value));
  field.setDecimals(scale == 1.0 ? 6 : 4);
  field.setSuffix({});
  field.setSingleStep(scale == 1.0 ? .01 : 1.0);
  field.setScrubStep(field.singleStep());
  field.setScrubModifierSteps(field.singleStep() * .1, field.singleStep() * 10.0);
  field.setDefaultValue(components(core::color_in_space(default_color_, rgb_encoding_))[channel] * scale);
  const auto help = QStringLiteral(
      "%1 numeric entry, scaled ×%2. Edit range %3 to %4; RGB is limited to ±65504 in scene-linear space. "
      "Drag %5 per step; Alt is 10× finer, Shift is 10× coarser. Escape cancels the picker edit. "
      "Other components are retained; encoding/scale switches do not edit color.")
      .arg(alpha ? QStringLiteral("Coverage alpha") : encoding_->currentText())
      .arg(scale).arg(low * scale).arg(high * scale).arg(field.singleStep());
  field.setToolTip(help);
  set_numeric_mixed(field, mixed_color_, mixed_color_ ? std::nullopt : std::optional{value});
  field.setAccessibleDescription((mixed_color_ ? QStringLiteral("Multiple color values. ") : QString{}) + help);
}

auto ColorPickerPopover::specs() const -> std::array<Spec, 3> {
  switch (model_) {
    case application::ColorModel::oklch: return {{{"L",0,100,1,"%"},{"C",0,0.4,3,""},{"H",0,360,1,"°"}}};
    case application::ColorModel::hwb: return {{{"H",0,360,1,"°"},{"W",0,100,1,"%"},{"B",0,100,1,"%"}}};
    case application::ColorModel::hsl: return {{{"H",0,360,1,"°"},{"S",0,100,1,"%"},{"L",0,100,1,"%"}}};
    case application::ColorModel::hsv: return {{{"H",0,360,1,"°"},{"S",0,100,1,"%"},{"V",0,100,1,"%"}}};
    case application::ColorModel::rgb: return {{{"R",0,255,0,""},{"G",0,255,0,""},{"B",0,255,0,""}}};
    case application::ColorModel::lab: return {{{"L",0,100,1,""},{"a",-128,128,1,""},{"b",-128,128,1,""}}};
    case application::ColorModel::cmyk: return {{{"C",0,100,1,"%"},{"M",0,100,1,"%"},{"Y",0,100,1,"%"}}};
  }
  return {};
}

void ColorPickerPopover::refresh_controls() {
  refreshing_ = true;
  if (model_ == application::ColorModel::oklch && component_state_)
    if (const auto state = component_state_())
      for (std::size_t i = 0; i < 3; ++i) if (state->explicit_values[i] || state->transient_values[i])
        channels_.values[i] = state->values[i] * (i == 0 ? 100.0 : 1.0);
  const auto model_specs = specs();
  const auto numeric = components(core::color_in_space(color_, rgb_encoding_));
  const auto defaults = application::color_channels(default_color_, model_, profile_);
  const double scale = rgba_normalized_ ? 1.0 : 255.0;
  constexpr auto& model_values = application::kColorModels;
  for (std::size_t index = 0; index < model_values.size(); ++index)
    mode_buttons_[index]->setChecked(model_values[index] == model_);
  const bool cmyk = model_ == application::ColorModel::cmyk;
  const bool lab = model_ == application::ColorModel::lab || cmyk;  // Absolute models.
  const bool oklch = model_ == application::ColorModel::oklch;
  // Unclipped OKLCH components remain editable outside the RGB gamut. Even a
  // temporary disable here ends Qt's active slider drag before component refresh.
  const bool model_editable = graphical_supported_ || lab || oklch;
  const auto graphical_help = cmyk ? cmyk_help()
      : lab
      ? QStringLiteral("CIELAB (D50) values, stored as Lab and unchanged by document profile changes. Sliders span L* 0–100 and a*/b* ±128; typed values may exceed them.")
      : oklch
      ? QStringLiteral("Absolute OKLCH coordinates, including signed and HDR colors, without gamut clipping. Marked slider portions exceed the document editing gamut or SDR range.")
      : graphical_supported_
      ? QStringLiteral("Relative graphical coordinates in %1: linear RGB = normalized RGB × %2 + %3. "
          "The signed/HDR range stays fixed while editing; numeric RGB and OKLCH remain absolute. "
          "Marked slider portions exceed the document editing gamut or SDR range.")
            .arg(encoding_->itemText(0)).arg(graphical_factor_).arg(graphical_offset_)
      : QStringLiteral("This color exceeds the finite graphical range. Use exact numeric RGB or OKLCH to return it to range; its authored values are retained.");
  for (std::size_t row = 0; row < 3; ++row) {
    const auto& spec = model_specs[row];
    if (!sliders_[row]->isSliderDown()) {
      if (reset_slider_ranges_[row]) {
        minima_[row] = spec.minimum; maxima_[row] = spec.maximum;
        reset_slider_ranges_[row] = false;
      }
      minima_[row] = std::min(minima_[row], channels_.values[row]);
      maxima_[row] = std::max(maxima_[row], channels_.values[row]);
    }
    labels_[row]->setText(QString::fromLatin1(spec.label));
    auto& field = *values_[row];
    field.setAccessibleName(mode_buttons_[static_cast<std::size_t>(model_)]->text() +
                           QStringLiteral(" component ") + QString::fromLatin1(spec.label));
    field.setEnabled(model_editable || model_ == application::ColorModel::rgb);
    if (field.typingActive()) {
      // A component edit can remain mixed when disabled tracks edit bases only.
      // Retain the input until editingFinished instead of submitting a placeholder.
    } else if (model_ == application::ColorModel::rgb) {
      configure_rgb_field(field, row, numeric[row] * scale, scale);
    } else {
      if (cmyk) field.setRange(0.0, 100.0);
      else if (lab) field.setRange(std::min(row == 0 ? 0.0 : -1000.0, channels_.values[row]),
                                  std::max(1000.0, channels_.values[row]));
      else if (oklch) field.setRange(std::min(row == 1 ? 0.0 : row == 0 ? -100000.0 : -1e9,
                                            channels_.values[row]),
                                    std::max(row == 2 ? 1e9 : 100000.0, channels_.values[row]));
      else field.setRange(spec.minimum, spec.maximum);
      field.setDecimals(oklch ? (row == 1 ? 6 : 3) : spec.decimals);
      field.setSuffix(QString::fromUtf8(spec.suffix));
      field.setDefaultValue(defaults.values[row]);
      field.setSingleStep(row == 1 && model_ == application::ColorModel::oklch ? .001 : 1.0);
      field.setScrubStep(field.singleStep());
      field.setScrubModifierSteps(field.singleStep() * .1, field.singleStep() * 10.0);
      field.setToolTip(graphical_help + QStringLiteral(" Drag %1 per step; Alt is 10× finer and Shift is 10× coarser. Escape cancels the picker edit.").arg(field.singleStep()));
      set_numeric_mixed(field, mixed_color_, mixed_color_ ? std::nullopt : std::optional{channels_.values[row]});
      field.setAccessibleDescription((mixed_color_ ? QStringLiteral("Multiple color values. ") : QString{}) + field.toolTip());
    }
    const double ratio = (channels_.values[row] - minima_[row]) / (maxima_[row] - minima_[row]);
    sliders_[row]->setValue(qRound(std::clamp(ratio, 0.0, 1.0) * 1000.0));
    sliders_[row]->setEnabled(model_editable);
    sliders_[row]->setToolTip(graphical_help);
    sliders_[row]->setAccessibleName(QString::fromLatin1(spec.label) + QStringLiteral(" normalized color slider"));
    sliders_[row]->configure(model_, channels_, static_cast<int>(row), minima_[row], maxima_[row], profile_,
                            graphical_offset_, graphical_factor_, color_);
  }
  refresh_black_row(cmyk, graphical_help, defaults.black);
  labels_[3]->setText(QStringLiteral("A")); minima_[3] = 0.0; maxima_[3] = 1.0;
  values_[3]->setAccessibleName(QStringLiteral("Model alpha"));
  configure_rgb_field(*values_[3], 3, color_.alpha, 1.0);
  sliders_[3]->setValue(qRound(color_.alpha * 1000.0));
  sliders_[3]->configure(model_, channels_, 3, 0.0, 1.0, profile_, graphical_offset_, graphical_factor_, color_);
  refresh_text(); refresh_component_fields(); refreshing_ = false;
  refresh_ink_row();
  if (refresh_animation_) refresh_animation_();
  for (auto* field : colorEditors()) if (field->property("dynamicAnimationDescription").toBool())
    field->setAccessibleDescription(field->accessibleDescription() + QStringLiteral("\n") +
        field->property("animationStatusTip").toString());
}

QString ColorPickerPopover::cmyk_help() const {
  // ICC-008: inks refer to the document CMYK profile; without a resolved one the
  // uncalibrated fallback presents them.
  if (!cmyk_profile_.isEmpty())
    return QStringLiteral("Process ink percentages in the document CMYK profile %1, stored as CMYK and kept "
                          "through RGB profile changes.").arg(cmyk_profile_);
  return QStringLiteral("Process ink percentages, stored as CMYK. The document has no resolved CMYK profile, so "
                        "they are shown with an uncalibrated conversion; choose one in the Artboard Manager.");
}

void ColorPickerPopover::refresh_black_row(bool cmyk, const QString& help, double default_black) {
  for (QWidget* widget : std::initializer_list<QWidget*>{black_label_, black_slider_, black_value_})
    widget->setVisible(cmyk);
  if (!cmyk) return;
  auto& field = *black_value_;
  field.setAccessibleName(QStringLiteral("CMYK component K"));
  if (!field.typingActive()) {
    field.setRange(0.0, 100.0); field.setDecimals(1); field.setSuffix(QStringLiteral("%"));
    field.setDefaultValue(default_black); field.setSingleStep(1.0); field.setScrubStep(1.0);
    field.setScrubModifierSteps(.1, 10.0);
    field.setToolTip(help + QStringLiteral(" Drag 1 per step; Alt is 10× finer and Shift is 10× coarser. Escape cancels the picker edit."));
    set_numeric_mixed(field, mixed_color_, mixed_color_ ? std::nullopt : std::optional{channels_.black});
    field.setAccessibleDescription((mixed_color_ ? QStringLiteral("Multiple color values. ") : QString{}) + field.toolTip());
  }
  black_slider_->setValue(qRound(std::clamp(channels_.black, 0.0, 100.0) * 10.0));
  black_slider_->setToolTip(help);
  black_slider_->setAccessibleName(QStringLiteral("K normalized color slider"));
  black_slider_->configure(model_, channels_, 4, 0.0, 100.0, profile_);
}

void ColorPickerPopover::refresh_text() {
  preview_->setColor(color_);
  preview_->setMixedColor(mixed_color_);
  sampler_->setColor(color_);
  const QSignalBlocker hex_blocked(hex_);
  hex_->setText(mixed_color_ ? QStringLiteral("—") : QString::fromStdString(core::color_hex(color_)));
  const auto display = components(core::color_in_space(color_, rgb_encoding_));
  for (std::size_t channel = 0; channel < rgba_.size(); ++channel) {
    const QSignalBlocker blocked(rgba_[channel]);
    const double scale = rgba_normalized_ ? 1.0 : 255.0;
    configure_rgb_field(*rgba_[channel], channel, display[channel] * scale, scale);
  }
  css_->setText(mixed_color_ ? QStringLiteral("—") : QString::fromStdString(application::color_model_css(
      model_ == application::ColorModel::lab || model_ == application::ColorModel::cmyk ? color_ : sdr_color(), model_)));
  refresh_gamut();
}

void ColorPickerPopover::refresh_gamut() {
  const auto label = [](core::ColorProfile profile) {
    const auto text = core::color_profile_label(profile);
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
  };
  const auto output = mixed_color_ || !output_profile_ ? application::GamutFit::inside
                                   : application::color_gamut_fit(color_, *output_profile_);
  // The display gamut is the canvas monitor's (ICC-002) when a profile is active.
  const auto& monitor = swatch_display_transform();
  const auto display_name = monitor ? QString::fromStdString(monitor->description) : QStringLiteral("sRGB");
  bool display = false;
  if (!mixed_color_ && monitor) {
    const auto linear = core::color_in_space(color_, core::ColorSpace::linear_srgb);
    const auto& m = monitor->to_display;
    for (std::size_t c = 0; c < 3; ++c)
      display = display || m[c * 3] * linear.red + m[c * 3 + 1] * linear.green + m[c * 3 + 2] * linear.blue < -1e-4;
  } else if (!mixed_color_) {
    display = application::color_gamut_fit(color_, core::ColorProfile::srgb) == application::GamutFit::outside;
  }
  QStringList clips, details;
  if (output != application::GamutFit::inside) {
    clips << label(*output_profile_) + QStringLiteral(" output");
    details << (output == application::GamutFit::outside
        ? QStringLiteral("Outside the %1 output gamut; PNG and JPEG export clip it.")
        : QStringLiteral("Above the %1 output range; PNG and JPEG export clip it.")).arg(label(*output_profile_));
  }
  if (display) {
    clips << display_name + QStringLiteral(" display");
    details << QStringLiteral("Outside the %1 display gamut; the canvas and swatches show it clipped.").arg(display_name);
  }
  gamut_->setVisible(!clips.isEmpty());
  if (clips.isEmpty()) return;
  gamut_->setText(QStringLiteral("Clips in ") + clips.join(QStringLiteral(" and ")));
  const auto help = details.join(QLatin1Char(' ')) +
      QStringLiteral(" The authored color keeps its unclamped values.");
  gamut_->setToolTip(help); gamut_->setAccessibleName(gamut_->text());
  gamut_->setAccessibleDescription(help);
}

}  // namespace vecto::ui::windows
