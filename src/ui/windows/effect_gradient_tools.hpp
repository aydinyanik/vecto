#pragma once
#include "gradient_sampling_controls.hpp"
#include "component_animation_controls.hpp"
#include "swatch_drop.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include <QtGui/QDropEvent>

namespace vecto::ui::windows {

// Shared FX adapter around the production ramp, desktop sampler and swatch drops.
class EffectGradientTools final : public QWidget {
 public:
  struct Callbacks {
    std::function<std::vector<core::EffectSelection>()> targets;
    std::function<bool()> begin;
    std::function<bool(const core::EffectProperties&)> stream;
    std::function<void()> finish, cancel, changed;
    std::function<void(QString)> failed;
    // Streams one new ramp stop into the open gesture.
    std::function<bool(const core::GradientStop&)> add_stop;
  };
  EffectGradientTools(core::EditorServices& editor, GradientRampControl* ramp, Callbacks callbacks, QWidget* parent)
      : QWidget(parent), editor_(editor), ramp_(ramp), callbacks_(std::move(callbacks)) {
    auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    interpolation_ = gradient_interpolation_combo(this);
    interpolation_->setObjectName("EffectGradientInterpolation");
    auto* form = new QFormLayout; layout->addLayout(form);
    auto* row = new QWidget(this); auto* fields = new QHBoxLayout(row); fields->setContentsMargins(0,0,0,0);
    fields->addWidget(interpolation_, 1);
    longest_hue_route_ = gradient_hue_route_button(row);
    longest_hue_route_->setObjectName("EffectGradientLongestHueRoute"); fields->addWidget(longest_hue_route_);
    bind_combo_default(interpolation_, interpolation_->findData(static_cast<int>(core::BlendColorSpace::oklch)));
    auto* label = bindings_.label(editor_, interpolation_, QStringLiteral("Interpolation"), {.animatable=true,.addresses=[this] {
      std::vector<core::AnimationPropertyAddress> result;
      for (const auto& target : callbacks_.targets())
        result.push_back({target.definition,core::effect_animation_property(target.effect,"ramp_interpolation")});
      return result;
    }}, [this] { refresh(); callbacks_.changed(); }, callbacks_.failed, this);
    form->addRow(label, row);
    if (auto* key = bindings_.leading(editor_, longest_hue_route_, {.animatable=true,.addresses=[this] {
      std::vector<core::AnimationPropertyAddress> result;
      for (const auto& target : callbacks_.targets())
        result.push_back({target.definition,core::effect_animation_property(target.effect,"ramp_longest_hue_route")});
      return result;
    }}, [this] { refresh(); callbacks_.changed(); }, callbacks_.failed, row)) key->hide();
    connect(longest_hue_route_, &QToolButton::clicked, this, [this](bool checked) {
      apply({.ramp_longest_hue_route=checked});
    });
    connect(interpolation_, &QComboBox::activated, this, [this](int index) {
      if (index >= 0) apply({.ramp_interpolation=static_cast<core::BlendColorSpace>(interpolation_->itemData(index).toInt())});
    });
    auto* actions = new QHBoxLayout; actions->setSpacing(6); layout->addLayout(actions);
    const auto action = [&](const char* name, const char* tip, core::GradientStopArrangement arrangement) {
      auto* button = new QPushButton(name, this); button->setObjectName(QString("EffectGradient%1").arg(name));
      button->setToolTip(tip); actions->addWidget(button);
      connect(button, &QPushButton::clicked, this, [this, arrangement] { apply({.ramp_arrangement=arrangement}); });
      return button;
    };
    action("Even", "Space all gradient stops evenly", core::GradientStopArrangement::even);
    action("Reverse", "Reverse gradient stops", core::GradientStopArrangement::reverse);
    double_ = action("Double", "Repeat the gradient twice", core::GradientStopArrangement::double_cycle);
    sampling_ = new GradientSamplingControls(ramp_, {
        [this](std::vector<core::GradientSample> samples) {
          const auto count = static_cast<std::uint16_t>(std::min<std::size_t>(256, samples.size()));
          apply({.ramp_sampling=core::SampledGradientIntent{std::move(samples),count}});
        },
        [this](std::size_t count) { return callbacks_.stream({.ramp_sample_count=static_cast<std::uint16_t>(count)}); },
        callbacks_.begin, callbacks_.finish, callbacks_.cancel}, this);
    layout->addWidget(sampling_);
    ramp_->setToolTip("Drop a gradient swatch to copy its ramp. Drop a color on a stop to replace it, or on an empty part of the ramp to add a stop. Hold Alt while dropping a Global color swatch to link the stop to it.");
    ramp_->setSwatchHooks([this](const core::Uuid& stop) {
      const auto addresses = stopAddresses(stop);
      return !addresses.empty() && std::ranges::all_of(addresses, [this](const auto& a) {
        return core::swatch_link(editor_.session.document(), a) != nullptr;
      });
    }, [this](QDropEvent* event, const core::Uuid& stop, bool drop) {
      const auto dragged = dragged_swatch(event->mimeData(), editor_.session.document());
      if (!dragged || dragged->swatch->kind != core::SwatchKind::gradient) {
        if (!stop.empty())
          return handle_swatch_drop(editor_, event, ramp_, stopAddresses(stop), drop, callbacks_.changed, callbacks_.failed);
        if (!dragged && !dragged_plain_color(event->mimeData())) return false;
        const auto color = accept_ramp_stop_drag(editor_, event, ramp_, drop, !callbacks_.targets().empty(), true);
        if (color) addDroppedStop(*event, *color);
        return true;
      }
      event->ignore();
      if (editor_.session.transaction_active() || callbacks_.targets().empty()) return true;
      if (drop) {
        const auto stops = core::sampled_gradient_swatch_stops(*dragged->source, dragged->id, editor_.timeline.current_frame());
        if (!stops) return true;
        core::SampledGradientIntent sampling;
        for (const auto& value : *stops) sampling.raw_stops.push_back({value.offset,value.color});
        std::ranges::stable_sort(sampling.raw_stops, {}, &core::GradientSample::offset);
        sampling.color_count = static_cast<std::uint16_t>(sampling.raw_stops.size());
        if (!callbacks_.begin()) return true;
        // The new ramp replaces every stop, so no stop may keep a color swatch link.
        std::vector<core::AnimationPropertyAddress> linked;
        for (const auto& value : ramp_->stops())
          for (auto& address : stopAddresses(value.id))
            if (core::swatch_link(editor_.session.document(), address)) linked.push_back(std::move(address));
        if ((!linked.empty() && !editor_.swatches.make_swatch_links_unique(linked).ok) ||
            !callbacks_.stream({.ramp_sampling=std::move(sampling)})) {
          callbacks_.cancel();
          return true;
        }
        callbacks_.finish();
      }
      event->setDropAction(Qt::CopyAction); event->accept(); return true;
    });
  }

  void cancelSampling() { sampling_->cancelSampling(); }

  void refresh() {
    const auto targets = callbacks_.targets();
    const auto* first = targets.empty() ? nullptr : entry(targets.front());
    sampling_->setEffect(first, first != nullptr);
    const QSignalBlocker blocked(interpolation_);
    interpolation_->setEnabled(first != nullptr);
    const bool mixed = first && std::ranges::any_of(targets, [this,first](const auto& target) {
      const auto* effect = entry(target); return effect && effect->ramp_interpolation != first->ramp_interpolation;
    });
    interpolation_->setCurrentIndex(first && !mixed ? interpolation_->findData(static_cast<int>(first->ramp_interpolation)) : -1);
    const bool mixed_hue = first && std::ranges::any_of(targets, [this,first](const auto& target) {
      const auto* effect = entry(target); return effect && effect->ramp_longest_hue_route != first->ramp_longest_hue_route;
    });
    longest_hue_route_->setEnabled(first != nullptr);
    show_gradient_hue_route(longest_hue_route_, first && !mixed_hue ? std::optional{first->ramp_longest_hue_route} : std::nullopt);
    ramp_->setInterpolation(first ? first->ramp_interpolation : core::BlendColorSpace::oklch,
                            first && first->ramp_longest_hue_route);
    bindings_.refresh();
    double_->setEnabled(first && std::ranges::all_of(targets, [this](const auto& target) {
      const auto* effect = entry(target); return effect && stops(*effect).size() <= 128;
    }));
  }

 private:
  const core::EffectEntry* entry(const core::EffectSelection& selection) const {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    if (!entries) return nullptr;
    const auto found = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
    return found == entries->end() ? nullptr : &*found;
  }
  static const std::vector<core::GradientStop>& stops(const core::EffectEntry& effect) {
    return effect.type == core::EffectType::contour_lines ? effect.contour.stops : effect.noise_texture.stops;
  }
  std::vector<core::AnimationPropertyAddress> stopAddresses(const core::Uuid& stop) const {
    const auto targets = callbacks_.targets();
    const auto* first = targets.empty() ? nullptr : entry(targets.front());
    if (!first) return {};
    const auto& source = stops(*first);
    const auto found = std::ranges::find(source, stop, &core::GradientStop::id);
    if (found == source.end()) return {};
    const auto index = std::size_t(found - source.begin());
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& target : targets) {
      const auto* effect = entry(target);
      if (!effect || stops(*effect).size() != source.size()) return {};
      addresses.push_back({target.definition,core::effect_animation_property(target.effect,
          core::noise_texture_stop_field(stops(*effect)[index].id,"color"))});
    }
    return addresses;
  }
  // A color dropped on an empty part of the ramp: one new stop, linked when Alt is held,
  // in one undo record.
  void addDroppedStop(QDropEvent& event, core::Color color) {
    const core::GradientStop stop{core::make_uuid_v7(), ramp_->dropOffset(event.position()), color};
    if (!callbacks_.begin()) {
      event.ignore();
      return;
    }
    if (!callbacks_.add_stop(stop)) {
      callbacks_.cancel();
      event.ignore();
      return;
    }
    const auto linked = apply_dragged_swatch(editor_, event, stopAddresses(stop.id));
    if (!linked.ok) {
      callbacks_.cancel();
      event.ignore();
      callbacks_.failed(QString::fromStdString(linked.message));
      return;
    }
    callbacks_.finish();
    callbacks_.changed();
  }
  bool apply(const core::EffectProperties& edit) {
    if (!callbacks_.begin() || !callbacks_.stream(edit)) return false;
    callbacks_.finish(); return true;
  }
  core::EditorServices& editor_;
  GradientRampControl* ramp_{};
  Callbacks callbacks_;
  GradientSamplingControls* sampling_{};
  AuthoredControlBindings bindings_;
  QComboBox* interpolation_{};
  QToolButton* longest_hue_route_{};
  QPushButton* double_{};
};
} // namespace vecto::ui::windows
