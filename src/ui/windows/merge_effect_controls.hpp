#pragma once
// The FX Graph Merge node's Merge tab (docs/features/fx-graph.md, section 14). Apply Mode
// and Blend edit the entry's blend mode and opacity, which the Compositing tab therefore
// does not show for Merge. Its Front transform uses the Transform FX's controls, shown
// below these.
#include "blend_mode_popup.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_fields.hpp"
#include <QtCore/QString>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class MergeEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  MergeEffectControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
                      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent);
  ~MergeEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);

 private:
  using S = core::MergeSettings;
  using P = core::MergePatch;
  struct Target {
    core::EffectSelection selection;
    core::EffectEntry entry;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  // `help` names the field's help entry when the shared FX property's would not fit Merge.
  void bind(QWidget* field, std::string name, std::string help = {});
  QWidget* row(const char* label, QWidget* field);
  void apply_mode_and_blend();
  void number(const char* label, const char* name, double S::* member, std::optional<double> P::* edit,
              double low, double high, double factor);
  void toggle(QLayout& layout, const char* label, const char* name, bool S::* member, std::optional<bool> P::* edit);
  bool begin();
  void stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  QWidget* operator_row_{};
  QWidget* burn_in_{};
  QWidget* additive_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  std::vector<std::function<void(const Entries&)>> updates_;
  bool active_{}, refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) { finish(result); }};
};

}  // namespace vecto::ui::windows
