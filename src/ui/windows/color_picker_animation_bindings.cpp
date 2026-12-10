#include "color_picker_animation_bindings.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "swatch_link_ui.hpp"

#include <QtCore/QScopedValueRollback>

#include <utility>

namespace vecto::ui::windows {

ColorPickerAnimationBindings::ColorPickerAnimationBindings(core::EditorServices& editor, ColorPickerPopover& picker, QString label,
    AnimationKeyButton::AddressProvider addresses, std::function<void()> changed,
    std::function<void(QString)> failed, ColorPickerEditing editing)
  : editor_(editor), editing_(std::move(editing)), picker_(&picker), addresses_(addresses) {
  const QPointer<CompactScrubbableSpinBox> exposure(picker.exposureEditor());
  const auto bind = [&](CompactScrubbableSpinBox* field) {
    if (field != picker.exposureEditor()) field->setProperty("dynamicAnimationDescription", true);
    auto* key = component_key(editor, label, [this, field, addresses] {
      auto targets = addresses();
      if (picker_) if (const auto channel = picker_->animationComponent(field))
        for (auto& target : targets) target.property = core::color_component_animation_property(target.property, *channel);
      return targets;
    },
        [this, changed] {
          const QScopedValueRollback command_acknowledgment(component_edit_active_, true);
          refresh(); if (changed) changed();
        }, failed, &picker, field);
    key->setBeforeCommand([exposure] { if (exposure) Q_EMIT exposure->editingFinished(); });
    keys_.push_back(key);
  };
  bind(picker.exposureEditor());
  for (auto* field : picker.colorEditors()) bind(field);
  picker.setComponentEditing([this, changed, failed](core::ColorAnimationComponent channel, double value) {
    const auto targets = addresses_();
    refreshHueHints(targets);
    const auto hints = powerlessHues();
    const auto previous_hues = hue_states_;
    const QScopedValueRollback editing_guard(component_edit_active_, true);
    const auto result = editing_.edit_component ? editing_.edit_component(targets, channel, value, hints)
        : editor_.colors.edit_color_component(targets, channel, value, nullptr, hints);
    refreshHueHints(targets);
    if (!result.ok) hue_states_ = previous_hues;
    else if (channel == core::ColorAnimationComponent::hue)
      for (auto& state : hue_states_) if (state.color) state.hue = value;
    if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return std::optional<core::Color>{}; }
    if (changed) changed();
    refresh();
    return targets.empty() ? (editing_.value ? editing_.value({}) : std::optional<core::Color>{})
        : colorValue(targets.front());
  }, [this] { return componentState(); }, [this] { refreshKeys(); });
  // Staging owners submit their own commands; links need the live document.
  if (!editing_.value) bindSwatches(changed, failed);
}

void ColorPickerAnimationBindings::bindSwatches(std::function<void()> changed, std::function<void(QString)> failed) {
  const auto report = [this, changed, failed](const core::ActionResult& result) {
    if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return; }
    if (changed) changed();
    refresh();
  };
  picker_->setSwatchHooks({
      .header = [this] { return swatchHeader(); },
      .swatches = [this] {
        std::vector<ColorPickerPopover::SwatchChoice> choices;
        const auto& document = editor_.session.document();
        for (const auto& swatch : document.swatches.swatches().swatches) {
          if (swatch.kind != core::SwatchKind::color) continue;
          choices.push_back({QString::fromStdString(swatch.id.text()), swatch_display_name(swatch),
              core::sampled_swatch_color(document, swatch.id, editor_.timeline.current_frame()).value_or(swatch.color),
              swatch.type != core::SwatchType::plain});
        }
        return choices;
      },
      .apply = [this, report](const QString& id, bool copy) {
        report(editor_.swatches.apply_swatch(core::Uuid{id.toStdString()}, addresses_(),
            copy ? core::SwatchApplyMode::copy : core::SwatchApplyMode::automatic));
      },
      .unlink = [this, report] {
        std::vector<core::AnimationPropertyAddress> linked;
        for (const auto& address : addresses_())
          if (core::swatch_link(editor_.session.document(), address)) linked.push_back(address);
        if (!linked.empty()) report(editor_.swatches.make_swatch_links_unique(linked));
      }});
}

ColorPickerPopover::SwatchHeader ColorPickerAnimationBindings::swatchHeader() const {
  using State = ColorPickerPopover::SwatchHeader::State;
  const auto addresses = addresses_();
  const auto& document = editor_.session.document();
  if (!addresses.empty() && std::ranges::all_of(addresses, [](const auto& address) {
        return address.property == core::kSwatchColorProperty;
      })) {
    const auto* swatch = document.swatches.find_swatch(addresses.front().owner);
    if (!swatch) return {};
    if (addresses.size() > 1)
      return {State::swatch, QStringLiteral("Editing %1 swatches").arg(addresses.size()), {}};
    return {State::swatch, QStringLiteral("Swatch '%1' · %2 uses").arg(swatch_display_name(*swatch))
        .arg(core::swatch_use_count(document, swatch->id)), {}};
  }
  const auto summary = summarize_swatch_links(document, addresses);
  if (summary.state == SwatchLinkSummary::State::linked)
    return {State::linked, QStringLiteral("%1 · edits affect %2 uses").arg(summary.name).arg(summary.uses),
            QStringLiteral("Unlink from '%1'").arg(summary.name)};
  if (summary.state == SwatchLinkSummary::State::mixed)
    return {State::mixed, QStringLiteral("Editing makes the linked targets unique"), summary.breakdown};
  return {};
}

ColorPickerAnimationBindings::~ColorPickerAnimationBindings() {
  if (picker_) { picker_->setComponentEditing({}, {}, {}); picker_->setSwatchHooks({}); }
  for (const auto& key : keys_) delete key.data();
}

void ColorPickerAnimationBindings::refresh() {
  const auto targets = addresses_();
  refreshHueHints(targets);
  const bool reset_coordinates = std::exchange(reset_coordinates_pending_, false);
  if (picker_ && !targets.empty())
    if (const auto color = colorValue(targets.front()))
      picker_->refreshAnimatedColor(*color, reset_coordinates);
  if (picker_ && picker_->isVisible()) picker_->refreshSwatches();
  refreshKeys();
}

const std::vector<QPointer<AnimationKeyButton>>& ColorPickerAnimationBindings::keys() const { return keys_; }

std::optional<core::Color> ColorPickerAnimationBindings::colorValue(const core::AnimationPropertyAddress& address) const {
  return editing_.value ? editing_.value(address)
      : displayed_color_value(editor_, address);
}

void ColorPickerAnimationBindings::refreshKeys() { for (const auto& key : keys_) if (key) key->refresh(); }

std::optional<double> ColorPickerAnimationBindings::enabledHue(const core::AnimationPropertyAddress& address) const {
  const auto& document = editor_.session.document();
  auto source = core::canonical_color_address(document, address);
  if (const auto* link = core::swatch_link(document, source)) source = swatch_color_address(link->swatch);
  if (const auto* track = document.find_container_animation_track(source.owner,
      core::color_component_animation_property(source.property, core::ColorAnimationComponent::hue));
      track && track->enabled)
    if (const auto value = core::sample_track(*track, editor_.timeline.current_frame())) return std::get<double>(*value);
  return {};
}

void ColorPickerAnimationBindings::refreshHueHints(const std::vector<core::AnimationPropertyAddress>& targets) {
  const auto frame = editor_.timeline.current_frame();
  const auto session = editor_.session.document_session_generation();
  const auto restore = editor_.session.document_restore_generation();
  const auto revision = editor_.session.document().mutation_revision();
  const bool own_submission = component_edit_active_ || (picker_ && picker_->colorEditInProgress());
  const bool reset = previous_frame_.has_value() &&
      (targets != previous_targets_ || frame != *previous_frame_ || session != previous_session_ ||
       restore != previous_restore_ || (!own_submission && revision != previous_revision_));
  if (reset) {
    hue_states_.clear();
    reset_coordinates_pending_ = true;
  }
  previous_targets_ = targets;
  previous_frame_ = frame;
  previous_session_ = session;
  previous_restore_ = restore;
  previous_revision_ = revision;
  if (hue_states_.empty()) {
    for (const auto& address : targets) hue_states_.push_back({address, {}, {}, {}});
    if (targets.empty() && editing_.value) hue_states_.push_back({{}, {}, {}, {}});
  }
  for (auto& state : hue_states_) {
    const auto color = colorValue(state.address);
    const auto staged = editing_.component
        ? editing_.component(state.address, core::ColorAnimationComponent::hue) : std::nullopt;
    const bool changed = state.color != color || state.staged_hue != staged;
    if (changed && state.color && !own_submission) {
      state.hue.reset();
      reset_coordinates_pending_ = true;
    }
    if (!color) state.hue.reset();
    else if (changed || !state.hue) {
      const auto channels = core::animation_oklch(*color);
      if (channels.chroma >= 1e-6)
        state.hue = state.hue
            ? *state.hue + core::color_hue_delta(*state.hue, channels.hue, core::ColorHueRoute::shortest)
            : channels.hue;
    }
    state.color = color;
    state.staged_hue = staged;
  }
}

std::vector<core::ColorComponentHueHint> ColorPickerAnimationBindings::powerlessHues() const {
  std::vector<core::ColorComponentHueHint> hints;
  for (const auto& state : hue_states_) {
    if (!state.color || core::animation_oklch(*state.color).chroma >= 1e-6) continue;
    auto hue = state.staged_hue;
    if (!hue) hue = enabledHue(state.address);
    if (!hue) hue = state.hue;
    if (hue) hints.push_back({state.address, *hue});
  }
  return hints;
}

std::optional<ColorPickerPopover::ComponentState> ColorPickerAnimationBindings::componentState() {
  refreshHueHints(addresses_());
  std::optional<ColorPickerPopover::ComponentState> state;
  for (const auto& memory : hue_states_) {
    const auto& address = memory.address;
    const auto& color = memory.color;
    if (!color) continue;
    ColorPickerPopover::ComponentState target_state;
    for (std::size_t i = 0; i < target_state.values.size(); ++i) {
      const auto channel = core::kColorAnimationComponents[i];
      target_state.values[i] = core::color_component_value(*color, channel);
      if (editing_.component) if (const auto staged = editing_.component(address, channel)) {
        target_state.values[i] = *staged;
        target_state.explicit_values[i] = true;
        continue;
      }
      if (channel == core::ColorAnimationComponent::hue) {
        if (const auto value = enabledHue(address)) {
          target_state.values[i] = *value;
          target_state.explicit_values[i] = true;
        } else if (target_state.values[1] < 1e-6 && memory.hue) {
          target_state.values[i] = *memory.hue;
          target_state.transient_values[i] = true;
        }
      }
    }
    if (!state) state = target_state;
    else for (std::size_t i = 0; i < target_state.values.size(); ++i) {
      state->mixed[i] = state->mixed[i] || std::abs(state->values[i] - target_state.values[i]) > 1e-6;
      // An explicit value on any target takes precedence over transient picker memory.
      state->explicit_values[i] = state->explicit_values[i] || target_state.explicit_values[i];
      state->transient_values[i] = state->transient_values[i] || target_state.transient_values[i];
    }
  }
  return state;
}

}  // namespace vecto::ui::windows
