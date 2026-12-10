#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto::ui::windows {
// FX Group Repeat: Iterations, where each pass starts and what the group keeps.
// More than one iteration runs the group's FX once per pass (core/fx_repeat.hpp);
// Steps among them take turns. Edits apply to every selected FX Group. The same card edits
// an FX Graph Repeat End's zone settings.
class FxGroupRepeatControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  FxGroupRepeatControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~FxGroupRepeatControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  struct Target { core::EffectSelection selection; core::RepeatIntent settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget* field, const char* name);
  QComboBox* choice(const char* label, const char* name, QStringList items, const char* tip);
  bool begin();
  bool stream(const core::RepeatPatch& patch);
  void apply(const core::RepeatPatch& patch);
  void finish(const core::ActionResult& result);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<QWidget*> keep_all_rows_;  // shown while any selected group keeps every pass
  // FX Group, or an FX Graph Repeat End (docs/features/fx-graph.md, section 17): a zone has no
  // Each Pass Starts From (its wiring decides) and starts with four passes.
  core::EffectType kind_{core::EffectType::group};
  QWidget* mode_row_{};
  QWidget* title_{};
  ui::ScrubbableDoubleSpinBox* iterations_{};
  std::vector<std::pair<QWidget*, std::pair<QString, QString>>> tips_;  // group text, zone help id
};
} // namespace vecto::ui::windows
