// CPANEL-004 gradient page: key markers in the picker, the picker edits the selected
// key, interpolation space, harmony ramps, even lightness and per-key print checks.
#include "color_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "appearance_color_edit_session.hpp"
#include "color_picker_support.hpp"
#include "color_field_picker.hpp"
#include "gradient_ramp_control.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "property_reset.hpp"
#include "swatch_link_ui.hpp"
#include "../numeric_field.hpp"
#include "vecto/application/color_metrics.hpp"
#include "vecto/application/color_picker.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/material_animation.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <utility>

namespace vecto::ui::windows {
namespace {

const core::AppearanceEntry* entry_in(const core::Document& document, const core::AppearanceEntrySelection& selection) {
  const auto* entries = document.appearance.appearance_entries(selection.target);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

std::vector<core::GradientStop> sorted(std::vector<core::GradientStop> stops) {
  std::ranges::stable_sort(stops, {}, &core::GradientStop::offset);
  return stops;
}

}  // namespace

std::optional<ColorPanel::GradientTarget> ColorPanel::gradientTarget() const {
  if (!callbacks_.targets) return std::nullopt;
  const auto& document = editor_.session.displayed_document();
  std::optional<GradientTarget> result;
  for (const auto& selection : callbacks_.targets(strokeActive())) {
    const auto* entry = entry_in(document, selection);
    bool path{};
    const auto* stops = entry ? ramp_of(*entry, path) : nullptr;
    if (!stops) continue;
    if (!result) {
      result = GradientTarget{{}, path, sorted(*stops),
                              path ? entry->path_length_material->interpolation : entry->material.interpolation,
                              path ? entry->path_length_material->longest_hue_route : entry->material.longest_hue_route};
    }
    if (result->path == path) result->entries.push_back(selection);
  }
  return result;
}

std::vector<core::PathGradientStopSelection> ColorPanel::stopSelections(const GradientTarget& target,
                                                                        const core::Uuid& stop) const {
  std::vector<core::PathGradientStopSelection> result;
  const auto primary = std::ranges::find(target.stops, stop, &core::GradientStop::id);
  if (primary == target.stops.end()) return result;
  const auto index = static_cast<std::size_t>(primary - target.stops.begin());
  for (const auto& selection : target.entries) {
    const auto* entry = entry_in(editor_.session.document(), selection);
    bool path{};
    const auto* stops = entry ? ramp_of(*entry, path) : nullptr;
    if (!stops || path != target.path) continue;
    // Duplicates share stop ids; otherwise the key at the same ramp position.
    if (std::ranges::find(*stops, stop, &core::GradientStop::id) != stops->end()) {
      result.push_back({selection, stop});
    } else {
      const auto ordered = sorted(*stops);
      if (index < ordered.size()) result.push_back({selection, ordered[index].id});
    }
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ColorPanel::gradientAddresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto target = gradientTarget();
  if (!target) return result;
  for (const auto& selection : target->entries) {
    core::AnimationPropertyAddress address{selection.target.id, target->path
        ? core::path_material_animation_property(selection.entry, field)
        : core::material_animation_property(selection.entry, field)};
    if (core::animatable_property_type(editor_.session.document(), address.owner, address.property) &&
        std::ranges::find(result, address) == result.end())
      result.push_back(std::move(address));
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ColorPanel::gradientStopAddresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto target = gradientTarget();
  if (!target) return result;
  for (const auto& selection : stopSelections(*target, gradient_stop_))
    result.push_back({selection.appearance.target.id,
        core::gradient_stop_animation_property(selection.appearance.entry, selection.stop, field, target->path)});
  return result;
}

// Inside an open key gesture (a midpoint drag or scrub) the edit streams into it.
void ColorPanel::editGradientStopShape(std::string_view field, core::AnimationValue value) {
  const auto target = gradientTarget();
  if (!target) return;
  const auto result = editor_.appearance.edit_gradient_stop_shape(stopSelections(*target, gradient_stop_), field,
                                                                  std::move(value), target->path);
  if (!result.ok || !editor_.session.transaction_active()) report(result);
  else if (callbacks_.preview) callbacks_.preview();
}

std::optional<core::Color> ColorPanel::selectedStopColor(const GradientTarget& target) const {
  const auto found = std::ranges::find(target.stops, gradient_stop_, &core::GradientStop::id);
  if (found == target.stops.end()) return std::nullopt;
  return found->color;
}

QWidget* ColorPanel::buildGradient() {
  auto* page = new QWidget(pages_);
  auto* page_layout = new QVBoxLayout(page);
  page_layout->setContentsMargins(0, 4, 0, 0);
  page_layout->setSpacing(6);
  auto* missing = new QLabel(page);
  missing->setObjectName(QStringLiteral("ColorPanelGradientMissing"));
  missing->setWordWrap(true);
  gradient_missing_ = missing;
  page_layout->addWidget(missing);
  gradient_from_harmony_ = new QPushButton(QStringLiteral("Create from Harmony"), page);
  gradient_from_harmony_->setObjectName(QStringLiteral("ColorPanelGradientFromHarmony"));
  gradient_from_harmony_->setToolTip(QStringLiteral(
      "Create a gradient on the active Fill or Stroke using the harmony below; replace the keys of existing gradients."));
  connect(gradient_from_harmony_, &QPushButton::clicked, this, [this] { gradientFromHarmony(); });
  page_layout->addWidget(gradient_from_harmony_);
  gradient_section_ = new QWidget(page);
  gradient_section_->setObjectName(QStringLiteral("ColorPanelGradient"));
  auto* section = new QVBoxLayout(gradient_section_);
  section->setContentsMargins(0, 0, 0, 0);
  section->setSpacing(6);
  const auto changed = [this] { if (callbacks_.changed) callbacks_.changed(); };
  const auto failed = [this](QString message) { if (callbacks_.failed) callbacks_.failed(std::move(message)); };
  const auto one_shot = [this](auto&& edit) {
    const auto target = gradientTarget();
    if (!target || editor_.session.transaction_active()) return;
    report(edit(*target));
  };
  gradient_ramp_ = new GradientRampControl({
      .selected = [this](const core::Uuid& stop) { gradient_stop_ = stop; refresh(); },
      .inserted = [this, one_shot](double offset, core::Color color) {
        one_shot([&](const GradientTarget& target) {
          return target.path ? editor_.appearance.add_path_gradient_stop(target.entries.front(), offset, color)
                             : editor_.appearance.add_gradient_stop(target.entries.front(), offset, color);
        });
      },
      .begin_move = [this] { return !editor_.session.transaction_active() &&
                                    editor_.session.begin_transaction("Move Gradient Key").ok; },
      .preview_move = [this](const core::Uuid& stop, double offset) {
        const auto target = gradientTarget();
        if (!target || !editor_.session.transaction_active()) return;
        const auto result = editor_.appearance.edit_gradient_components(stopSelections(*target, stop), offset, false, target->path);
        if (!result.ok) report(result);
        else if (callbacks_.preview) callbacks_.preview();
      },
      .removed = [this, one_shot](const core::Uuid& stop) {
        one_shot([&](const GradientTarget& target) {
          return target.path ? editor_.appearance.delete_path_gradient_stops(stopSelections(target, stop))
                             : editor_.appearance.delete_gradient_stop(target.entries.front(), stop);
        });
      },
      .finish_move = [this] { if (editor_.session.transaction_active()) report(editor_.session.commit_transaction()); },
      .cancel_move = [this] {
        if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
        if (callbacks_.changed) callbacks_.changed();
      },
      .changed = [this](const std::vector<core::GradientStop>& stops) {
        const auto target = gradientTarget();
        if (!target || editor_.session.transaction_active()) return false;
        const auto result = editor_.appearance.set_gradient_value(target->entries, stops, target->path);
        report(result);
        return result.ok;
      },
      .preview_midpoint = [this](const core::Uuid& stop, double midpoint) {
        if (!editor_.session.transaction_active()) return;
        gradient_stop_ = stop;
        editGradientStopShape("midpoint", midpoint);
      }}, gradient_section_);
  // The same swatch drops as the Fill and Stroke gradient editors.
  bind_gradient_swatch_drops(editor_, *gradient_ramp_,
      [this] {
        std::vector<core::AnimationPropertyAddress> fields;
        const auto target = gradientTarget();
        if (target)
          for (const auto& selection : target->entries)
            fields.push_back({selection.target.id, core::gradient_field_property(selection.entry, target->path)});
        return fields;
      },
      [this](const core::Uuid& stop) {
        std::vector<core::AnimationPropertyAddress> colors;
        const auto target = gradientTarget();
        if (target)
          for (const auto& selection : stopSelections(*target, stop))
            colors.push_back({selection.appearance.target.id,
                core::gradient_stop_animation_property(selection.appearance.entry, selection.stop, "color", target->path)});
        return colors;
      },
      changed, failed);
  gradient_ramp_->setObjectName(QStringLiteral("ColorPanelGradientRamp"));
  section->addWidget(gradient_ramp_);
  const auto color_adjustment = [&](bool saturation) {
    const auto component = saturation ? core::ColorAnimationComponent::chroma : core::ColorAnimationComponent::hue;
    auto* field = new ui::ScrubbableDoubleSpinBox(gradient_section_);
    field->setObjectName(saturation ? QStringLiteral("ColorPanelGradientSaturation")
                                    : QStringLiteral("ColorPanelGradientHueOffset"));
    field->setFieldLabel(saturation ? QStringLiteral("Saturation") : QStringLiteral("Hue offset"));
    field->setAccessibleName(saturation ? QStringLiteral("Gradient saturation") : QStringLiteral("Gradient hue offset"));
    field->setRange(saturation ? 0 : -360, saturation ? 200 : 360);
    field->setDecimals(1);
    field->setDefaultValue(saturation ? 100 : 0);
    field->setValue(saturation ? 100 : 0);
    field->setSingleStep(1);
    field->setScrubStep(1);
    field->setScrubModifierSteps(.1, 10);
    field->setSuffix(saturation ? QStringLiteral("%") : QStringLiteral("°"));
    const auto help = saturation ? QStringLiteral(
        "Scale every gradient key's own OKLCH chroma; 0% is gray, 100% unchanged, 200% twice as colorful. "
        "Lightness, hue and alpha stay intact. Alt: 0.1%, Shift: 10%. "
        "Reset restores this gesture's start; Escape cancels. Accepted gestures return to 100%. "
        "Animation actions key the gradient keys' chroma channels.") : QStringLiteral(
        "Rotate every gradient key's own OKLCH hue, preserving lightness, chroma and alpha. "
        "Alt: 0.1°, Shift: 10°. Zero/Reset restores this gesture's start; Escape cancels. "
        "Accepted gestures return to zero. Animation actions key the gradient keys' hue channels.");
    field->setToolTip(help);
    field->setAccessibleDescription(help);
    field->installEventFilter(this);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, component](double value) {
      if (!refreshing_) previewGradientColorEdit(component, value);
    });
    // Focus leaving one field must not commit the other field's active gesture.
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, component] {
      if (!gradient_color_edit_ || gradient_color_component_ == component) finishGradientColorEdit(true);
    });
    field->setStepFinishedCallback([this] { finishGradientColorEdit(true); });
    field->setEditingCanceledCallback([this] { finishGradientColorEdit(false); });
    auto* key = gradient_bindings_.leading(editor_, field,
        {.animatable = true, .label = saturation ? QStringLiteral("Gradient Chroma") : QStringLiteral("Gradient Hue"),
         .addresses = [this, component] {
          auto addresses = gradientColorAddresses();
          for (auto& address : addresses)
            address.property = core::color_component_animation_property(address.property, component);
          return addresses;
        }, .compound = true}, changed, failed, gradient_section_);
    key->setBeforeCommand([this] { finishGradientColorEdit(true); });
    section->addWidget(field);
    return field;
  };
  gradient_hue_ = color_adjustment(false);
  gradient_saturation_ = color_adjustment(true);

  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  gradient_interpolation_ = gradient_interpolation_combo(gradient_section_);
  gradient_interpolation_->setObjectName(QStringLiteral("ColorPanelGradientInterpolation"));
  bind_combo_default(gradient_interpolation_,
                     gradient_interpolation_->findData(static_cast<int>(core::BlendColorSpace::oklch)));
  connect(gradient_interpolation_, &QComboBox::activated, this, [this](int index) {
    const auto target = gradientTarget();
    if (!target || editor_.session.transaction_active()) return;
    core::MaterialProperties properties;
    properties.interpolation = static_cast<core::BlendColorSpace>(gradient_interpolation_->itemData(index).toInt());
    report(target->path ? editor_.appearance.set_path_gradient_properties(target->entries, properties)
                        : editor_.appearance.set_material_properties(target->entries, properties));
  });
  auto* label = gradient_bindings_.label(editor_, gradient_interpolation_, QStringLiteral("Interpolation"),
      {.animatable = true, .addresses = [this] { return gradientAddresses("interpolation"); }},
      changed, failed, gradient_section_);
  auto* interpolation_row = new QWidget(gradient_section_);
  auto* interpolation_layout = new QHBoxLayout(interpolation_row);
  interpolation_layout->setContentsMargins(0, 0, 0, 0);
  interpolation_layout->addWidget(gradient_interpolation_, 1);
  gradient_longest_hue_route_ = gradient_hue_route_button(interpolation_row);
  gradient_longest_hue_route_->setObjectName(QStringLiteral("ColorPanelGradientLongestHueRoute"));
  interpolation_layout->addWidget(gradient_longest_hue_route_);
  if (auto* key = gradient_bindings_.leading(editor_, gradient_longest_hue_route_,
      {.animatable=true,.addresses=[this] { return gradientAddresses("longest_hue_route"); }},
      changed, failed, interpolation_row)) key->hide();
  connect(gradient_longest_hue_route_, &QToolButton::clicked, this, [this](bool checked) {
    const auto target = gradientTarget();
    if (!target || editor_.session.transaction_active()) return;
    core::MaterialProperties properties; properties.longest_hue_route = checked;
    report(target->path ? editor_.appearance.set_path_gradient_properties(target->entries, properties)
                        : editor_.appearance.set_material_properties(target->entries, properties));
  });
  form->addRow(label, interpolation_row);

  // The selected key's section shape: Interpolation and Midpoint.
  gradient_stop_interpolation_ = gradient_stop_interpolation_combo(gradient_section_);
  gradient_stop_interpolation_->setObjectName(QStringLiteral("ColorPanelGradientStopInterpolation"));
  gradient_stop_midpoint_ = gradient_stop_midpoint_field(gradient_section_);
  gradient_stop_midpoint_->setObjectName(QStringLiteral("ColorPanelGradientStopMidpoint"));
  connect(gradient_stop_interpolation_, &QComboBox::activated, this, [this](int index) {
    if (editor_.session.transaction_active()) return;
    editGradientStopShape("interpolation", std::string(core::gradient_stop_interpolation_name(
        gradient_stop_interpolation_at(gradient_stop_interpolation_, index))));
  });
  connect(gradient_stop_midpoint_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (!editor_.session.transaction_active() &&
        !editor_.session.begin_transaction("Set Gradient Key Midpoint").ok) return;
    editGradientStopShape("midpoint", value / 100.0);
  });
  connect(gradient_stop_midpoint_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (editor_.session.transaction_active()) report(editor_.session.commit_transaction());
  });
  gradient_stop_midpoint_->setEditingCanceledCallback([this] {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    if (callbacks_.changed) callbacks_.changed();
  });
  auto* shape_label = gradient_bindings_.label(editor_, gradient_stop_interpolation_, QStringLiteral("Key Blend"),
      {.animatable = true, .addresses = [this] { return gradientStopAddresses("interpolation"); }},
      changed, failed, gradient_section_);
  auto* shape_row = new QWidget(gradient_section_);
  auto* shape_layout = new QHBoxLayout(shape_row);
  shape_layout->setContentsMargins(0, 0, 0, 0);
  shape_layout->addWidget(gradient_stop_interpolation_, 1);
  if (auto* key = gradient_bindings_.leading(editor_, gradient_stop_midpoint_,
          {.animatable = true, .addresses = [this] { return gradientStopAddresses("midpoint"); }},
          changed, failed, shape_row))
    shape_layout->addWidget(key, 0, Qt::AlignVCenter);
  shape_layout->addWidget(gradient_stop_midpoint_, 1);
  form->addRow(shape_label, shape_row);
  section->addLayout(form);

  auto* actions = new QHBoxLayout;
  actions->setSpacing(4);
  const auto action = [&](const QString& text, const QString& tip, const QString& name) {
    auto* button = new QPushButton(text, gradient_section_);
    button->setObjectName(name);
    button->setToolTip(tip);
    actions->addWidget(button);
    return button;
  };
  auto* sort = new QComboBox(gradient_section_);
  sort->setObjectName(QStringLiteral("ColorPanelGradientSort"));
  sort->setAccessibleName(QStringLiteral("Sort gradient keys"));
  sort->setPlaceholderText(QStringLiteral("Sort keys"));
  sort->setToolTip(QStringLiteral("Order keys by OKLCH color; keeps their spacing, identities and color animation"));
  for (const auto& [name, component] : {
      std::pair{QStringLiteral("Hue"), core::ColorAnimationComponent::hue},
      std::pair{QStringLiteral("Lightness"), core::ColorAnimationComponent::lightness},
      std::pair{QStringLiteral("Chroma"), core::ColorAnimationComponent::chroma}}) {
    sort->addItem(name, static_cast<int>(component));
  }
  sort->setCurrentIndex(-1);
  connect(sort, &QComboBox::activated, this, [this, sort](int index) {
    const auto component = static_cast<core::ColorAnimationComponent>(sort->itemData(index).toInt());
    sort->setCurrentIndex(-1);
    sortGradient(component);
  });
  actions->addWidget(sort, 1);
  connect(action(QStringLiteral("Even Lightness"),
                 QStringLiteral("Space key lightness evenly from the first to the last key (keeps hue and chroma)"),
                 QStringLiteral("ColorPanelGradientEvenLightness")),
          &QPushButton::clicked, this, [this] {
    const auto gamut = this->gamut();
    editStops("Even Gradient Lightness", [gamut](std::vector<core::GradientStop> stops) {
      if (stops.size() < 3) return stops;
      const double from = core::animation_oklch(stops.front().color).lightness;
      const double to = core::animation_oklch(stops.back().color).lightness;
      const double first = stops.front().offset, span = stops.back().offset - first;
      for (auto& stop : stops) {
        auto oklch = core::animation_oklch(stop.color);
        oklch.lightness = std::lerp(from, to, span > 0 ? (stop.offset - first) / span : 0.0);
        const double alpha = stop.color.alpha;
        stop.color = application::gamut_map_oklch(core::animation_rgb(oklch), gamut);
        stop.color.alpha = alpha;
      }
      return stops;
    });
  });
  section->addLayout(actions);
  gradient_status_ = new QLabel(gradient_section_);
  gradient_status_->setObjectName(QStringLiteral("ColorPanelGradientStatus"));
  gradient_status_->setWordWrap(true);
  section->addWidget(gradient_status_);
  gradient_section_->hide();
  page_layout->addWidget(gradient_section_);
  page_layout->addStretch(1);
  return page;
}

void ColorPanel::editStops(const char* label, const std::function<std::vector<core::GradientStop>(
    std::vector<core::GradientStop>)>& edit) {
  const auto target = gradientTarget();
  if (!target || editor_.session.transaction_active()) return;
  auto result = editor_.session.begin_transaction(label);
  if (!result.ok) { report(result); return; }
  result = editor_.appearance.set_gradient_value(target->entries, edit(target->stops), target->path);
  if (!result.ok) {
    (void)editor_.session.cancel_transaction();
    report(result);
    return;
  }
  report(editor_.session.commit_transaction());
}

void ColorPanel::gradientFromHarmony() {
  if (!callbacks_.targets || harmony_colors_.size() < 2 || editor_.session.transaction_active()) return;
  const auto entries = callbacks_.targets(strokeActive());
  if (entries.empty()) return;
  const auto colors = harmony_colors_;
  auto result = editor_.session.begin_transaction("Gradient from Harmony");
  if (!result.ok) { report(result); return; }
  for (const auto& selection : entries) {
    const auto* entry = entry_in(editor_.session.displayed_document(), selection);
    if (!entry) { result = {false, "Gradient target is missing"}; break; }
    bool path = entry->kind == core::AppearanceEntryKind::stroke;
    if (!ramp_of(*entry, path)) {
      result = path ? editor_.appearance.set_path_length_material({selection}, true)
                    : editor_.appearance.set_fill_material_type({selection}, core::FillMaterialType::linear_gradient);
      if (!result.ok) break;
    }
    entry = entry_in(editor_.session.displayed_document(), selection);
    const auto* existing = entry ? ramp_of(*entry, path) : nullptr;
    if (!existing) { result = {false, "Gradient could not be created"}; break; }
    const auto previous = sorted(*existing);
    std::vector<core::GradientStop> stops;
    for (std::size_t i = 0; i < colors.size(); ++i) {
      core::GradientStop stop;
      if (i < previous.size()) stop.id = previous[i].id;
      stop.offset = static_cast<double>(i) / static_cast<double>(colors.size() - 1);
      stop.color = colors[i];
      stops.push_back(std::move(stop));
    }
    result = editor_.appearance.set_gradient_value({selection}, stops, path);
    if (!result.ok) break;
  }
  if (!result.ok) { (void)editor_.session.cancel_transaction(); report(result); return; }
  report(editor_.session.commit_transaction());
}

void ColorPanel::sortGradient(core::ColorAnimationComponent component) {
  const auto target = gradientTarget();
  if (!target || editor_.session.transaction_active()) return;
  // Capture each owner's displayed keys before editing: heterogeneous gradients
  // retain their own colors/identities, and only offsets participate in animation.
  std::vector<std::pair<core::AppearanceEntrySelection, std::vector<core::GradientStop>>> ramps;
  for (const auto& selection : target->entries) {
    const auto* entry = entry_in(editor_.session.displayed_document(), selection);
    bool path{};
    if (const auto* stops = entry ? ramp_of(*entry, path) : nullptr)
      ramps.emplace_back(selection, sorted(*stops));
  }
  auto result = editor_.session.begin_transaction("Sort Gradient Keys");
  if (!result.ok) { report(result); return; }
  for (auto& [selection, stops] : ramps) {
    std::vector<double> offsets;
    for (const auto& stop : stops) offsets.push_back(stop.offset);
    std::ranges::stable_sort(stops, {}, [component](const core::GradientStop& stop) {
      return core::color_component_value(stop.color, component);
    });
    for (std::size_t i = 0; result.ok && i < stops.size(); ++i)
      result = editor_.appearance.edit_gradient_components({{selection, stops[i].id}}, offsets[i], false, target->path);
    if (!result.ok) break;
  }
  if (!result.ok) { (void)editor_.session.cancel_transaction(); report(result); return; }
  report(editor_.session.commit_transaction());
}

std::vector<core::AnimationPropertyAddress> ColorPanel::gradientColorAddresses() const {
  std::vector<core::AnimationPropertyAddress> addresses;
  const auto target = gradientTarget();
  if (!target) return addresses;
  for (const auto& selection : target->entries) {
    const auto* entry = entry_in(editor_.session.displayed_document(), selection);
    bool path{};
    const auto* stops = entry ? ramp_of(*entry, path) : nullptr;
    if (!stops) continue;
    for (const auto& stop : *stops) {
      core::AnimationPropertyAddress address{selection.target.id,
          core::gradient_stop_animation_property(selection.entry, stop.id, "color", path)};
      address = core::linked_gradient_stop_address(editor_.session.document(), address).value_or(address);
      if (std::ranges::find(addresses, address) == addresses.end()) addresses.push_back(std::move(address));
    }
  }
  return addresses;
}

void ColorPanel::previewGradientColorEdit(core::ColorAnimationComponent component, double value) {
  if (gradient_color_edit_ && gradient_color_component_ != component) finishGradientColorEdit(true);
  const bool saturation = component == core::ColorAnimationComponent::chroma;
  if (value == (saturation ? 100 : 0)) { finishGradientColorEdit(false); return; }
  if (!gradient_color_edit_) {
    auto target = gradientTarget();
    if (!target || editor_.session.transaction_active()) return;
    const auto addresses = gradientColorAddresses();
    if (addresses.empty()) return;
    const auto result = editor_.session.begin_transaction(saturation ? "Gradient Saturation" : "Offset Gradient Hue");
    if (!result.ok) { report(result); return; }
    gradient_color_edit_ = std::move(target);
    gradient_color_source_ = editor_.session.document();
    gradient_color_component_ = component;
    gradient_color_frame_ = editor_.timeline.current_frame();
    gradient_color_session_ = editor_.session.document_session_generation();
    for (const auto& address : addresses) {
      const auto color = displayed_color_value(editor_, address);
      if (!color) { finishGradientColorEdit(false); report({false, "Gradient key color is missing"}); return; }
      double start = core::color_component_value(*color, component);
      // Preserve multiple authored turns instead of rebasing an active scalar
      // track to the wrapped hue of its sampled RGB color.
      const auto property = core::color_component_animation_property(address.property, component);
      if (const auto* track = editor_.session.document().find_container_animation_track(address.owner, property); track && track->enabled)
        if (const auto sampled = core::sample_track(*track, gradient_color_frame_)) start = std::get<double>(*sampled);
      gradient_color_starts_.push_back({address, start});
    }
  }
  if (gradient_color_frame_ != editor_.timeline.current_frame() || gradient_color_session_ != editor_.session.document_session_generation()) {
    finishGradientColorEdit(false);
    return;
  }
  for (const auto& start : gradient_color_starts_) {
    const auto result = editor_.colors.edit_color_component({start.color}, component,
        saturation ? start.value * value / 100 : start.value + value, &*gradient_color_source_);
    if (!result.ok) { finishGradientColorEdit(false); report(result); return; }
  }
  refresh();
  if (callbacks_.preview) callbacks_.preview();
}

void ColorPanel::finishGradientColorEdit(bool apply) {
  const bool active = gradient_color_edit_.has_value();
  gradient_color_edit_.reset();
  gradient_color_starts_.clear();
  gradient_color_source_.reset();
  if (gradient_hue_) { const QSignalBlocker block(gradient_hue_); gradient_hue_->setValue(0); }
  if (gradient_saturation_) { const QSignalBlocker block(gradient_saturation_); gradient_saturation_->setValue(100); }
  if (active && editor_.session.transaction_active())
    report(apply ? editor_.session.commit_transaction() : editor_.session.cancel_transaction());
}

void ColorPanel::refreshGradient() {
  if (!gradient_section_) return;
  auto target = gradientTarget();
  if (gradient_color_edit_ && (!target || target->entries != gradient_color_edit_->entries ||
      target->path != gradient_color_edit_->path || gradient_color_frame_ != editor_.timeline.current_frame() ||
      gradient_color_session_ != editor_.session.document_session_generation())) {
    finishGradientColorEdit(false);
    target = gradientTarget();
  }
  gradient_section_->setVisible(target.has_value());
  gradient_missing_->setVisible(!target);
  const bool exists = targetState(strokeActive()).exists;
  static_cast<QLabel*>(gradient_missing_)->setText(exists
      ? QStringLiteral("Choose a harmony below, then create a gradient for the active Fill or Stroke.")
      : QStringLiteral("Select objects to create a gradient from a harmony."));
  gradient_from_harmony_->setEnabled(exists);
  gradient_from_harmony_->setText(target ? QStringLiteral("Replace from Harmony") : QStringLiteral("Create from Harmony"));
  if (!target) {
    gradient_stop_ = {};
    picker_->setFieldMarkers({});
    return;
  }
  if (std::ranges::find(target->stops, gradient_stop_, &core::GradientStop::id) == target->stops.end())
    gradient_stop_ = target->stops.front().id;
  gradient_ramp_->setStops(target->stops, gradient_stop_);
  gradient_ramp_->setInterpolation(target->interpolation, target->longest_hue_route);
  show_gradient_stop_shape(gradient_stop_interpolation_, gradient_stop_midpoint_, target->stops, gradient_stop_);
  bool mixed{}, mixed_hue{};
  for (const auto& selection : target->entries)
    if (const auto* entry = entry_in(editor_.session.displayed_document(), selection)) {
      bool path{};
      if (!ramp_of(*entry, path)) continue;
      const auto space = path ? entry->path_length_material->interpolation : entry->material.interpolation;
      mixed = mixed || space != target->interpolation;
      const bool longest = path ? entry->path_length_material->longest_hue_route : entry->material.longest_hue_route;
      mixed_hue = mixed_hue || longest != target->longest_hue_route;
    }
  gradient_interpolation_->setCurrentIndex(mixed ? -1 : gradient_interpolation_->findData(static_cast<int>(target->interpolation)));
  show_gradient_hue_route(gradient_longest_hue_route_, mixed_hue ? std::nullopt : std::optional{target->longest_hue_route});
  gradient_bindings_.refresh();
  std::vector<core::Color> colors;
  int active = -1;
  for (const auto& stop : target->stops) {
    if (stop.id == gradient_stop_) active = static_cast<int>(colors.size());
    colors.push_back(stop.color);
  }
  const auto outside = hasPressProfile() ? std::ranges::count(printable(colors), 0) : 0;
  gradient_status_->setText(QStringLiteral("%1 keys%2").arg(colors.size()).arg(
      outside ? QStringLiteral(" · %1 outside the press gamut").arg(outside) : QString{}));
  gradient_status_->setStyleSheet(outside ? QStringLiteral("color:#E8A13A;") : QStringLiteral("color:#AAAAAA;"));
  picker_->setFieldMarkers(std::move(colors), active);
}

bool ColorPanel::beginPickerEdit() {
  if (reference_) return true;  // Explores from the reference; nothing is edited.
  if (inkActive()) {
    // The brush color is tool state: no document transaction, Escape restores it.
    ink_edit_ = callbacks_.ink_color();
    return true;
  }
  if (auto target = gradientTarget(); target && selectedStopColor(*target)) {
    if (editor_.session.transaction_active()) return false;
    const auto result = editor_.session.begin_transaction("Set Gradient Key Color");
    if (!result.ok) { report(result); return false; }
    stop_edit_ = std::move(*target);
    return true;
  }
  return (strokeActive() ? *stroke_session_ : *fill_session_).begin();
}

void ColorPanel::previewPickerEdit(core::Color color) {
  if (reference_) {
    reference_->color = color;
    refreshPicker();
    refreshHarmony(color);
    return;
  }
  refreshHarmony(color);  // Harmony markers follow the live color.
  if (ink_edit_) {
    callbacks_.set_ink(color);
    return;
  }
  if (!stop_edit_) {
    (strokeActive() ? *stroke_session_ : *fill_session_).preview(color);
    return;
  }
  const auto result = editor_.appearance.edit_gradient_components(stopSelections(*stop_edit_, gradient_stop_), color, true,
                                                       stop_edit_->path);
  if (!result.ok) {
    cancelPickerEdit();
    report(result);
    return;
  }
  if (callbacks_.preview) callbacks_.preview();
}

void ColorPanel::commitPickerEdit() {
  if (reference_) {
    refreshHarmony();
    return;
  }
  if (ink_edit_) {
    const auto start = *std::exchange(ink_edit_, std::nullopt);
    const auto color = callbacks_.ink_color();
    if (color != start) editor_.swatches.note_recent_color(color);
    if (callbacks_.changed) callbacks_.changed();
    return;
  }
  if (!stop_edit_) {
    (strokeActive() ? *stroke_session_ : *fill_session_).commit();
    return;
  }
  stop_edit_.reset();
  if (editor_.session.transaction_active()) report(editor_.session.commit_transaction());
}

void ColorPanel::cancelPickerEdit() {
  if (reference_) {
    refreshPicker();
    refreshHarmony();
    return;
  }
  if (ink_edit_) {
    callbacks_.set_ink(*std::exchange(ink_edit_, std::nullopt));
    refreshPicker();
    refreshHarmony();
    return;
  }
  if (!stop_edit_) {
    (strokeActive() ? *stroke_session_ : *fill_session_).cancel();
    return;
  }
  stop_edit_.reset();
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  if (callbacks_.changed) callbacks_.changed();
}

}  // namespace vecto::ui::windows
