#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "hold_compare_button.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/effect_fields.hpp"
#include <QtCore/QString>
#include <vector>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Uses the ordinary FX selection, transactions and authored bindings. Controls
// are retained while scrubbing; changing a target only refreshes picker choices.
// With `mask_input` they edit the Mask input of FX Graph nodes instead (the selected
// entries' own `mask`; docs/features/fx-graph.md, section 14): the same settings without
// Source, Source stage and Target, which the wire and the node supply.
class MaskControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  MaskControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent,
      bool mask_input = false);
  ~MaskControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S = core::MaskSettings; using P = core::MaskPatch;
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::Uuid> sources() const;
  void bind(QWidget* field, std::string name, bool animatable = true);
  QWidget* row(const char* label, QWidget* field);
  void target_categories();
  void toggle_target(core::MaskTarget category, bool enabled);
#include "mask_control_fields.inc"
  bool begin();
  void stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void end_compare();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_; SelectionProvider selected_;
  std::function<void()> changed_, previewed_; std::function<void(QString)> failed_;
  QVBoxLayout* layout_{}; QWidget *target_row_{}, *placement_row_{};
  bool mask_input_{};
  // Reset values: a Mask input defaults to Contribution placement.
  S defaults_{};
  AuthoredControlBindings bindings_; InspectorRefresh refresh_;
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<HoldCompareButton*> compare_buttons_;
  std::uint64_t compare_token_{};
  bool active_{}, refreshing_{}, destroying_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
};
} // namespace vecto::ui::windows
