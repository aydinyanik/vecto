#pragma once
#include "canonical_noise_remap_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "noise_animation_controls.hpp"
#include "noise_settings_control.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <cmath>
#include <QtCore/QString>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Permanent controls: sampled modes change visibility, never widget identity.
class TransitionEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  TransitionEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~TransitionEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S = core::TransitionSettings; using P = core::TransitionPatch;
  using Mode = core::TransitionMode; using Shape = core::TransitionShape;
  using Pattern = core::TransitionPattern; using Luma = core::TransitionLuma;
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  using Predicate = std::function<bool(const S&)>;
  Entries targets() const;
  auto addresses(const std::string& name) const {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& target : targets()) result.push_back({target.selection.definition,
        core::effect_animation_property(target.selection.effect,name)});
    return result;
  }
  void bind(QWidget* field, const std::string& name);
  static core::EffectProperties properties(const P& patch);
  QWidget* add(QWidget* widget, Predicate visible = {});
  QWidget* row(const char* label, QWidget* field);
  QWidget* pair(QWidget* x, QWidget* y);
#include "transition_effect_fields.inc"
#include "transition_effect_setup.inc"
#include "transition_effect_editing.inc"
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_,previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  NoiseSettingsControl* noise_{};
  CanonicalNoiseRemapControl* remap_{};
  bool active_{},refreshing_{};
  EditGesture gesture_{editor_,[this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,Predicate>> visibility_;
  // Group titles show while any row added after them (up to the next title) is shown.
  std::vector<std::pair<QWidget*,std::vector<QWidget*>>> groups_;
};
} // namespace vecto::ui::windows
