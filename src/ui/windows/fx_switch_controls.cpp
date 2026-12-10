#include "fx_switch_controls.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
FxSwitchControls::FxSwitchControls(core::EditorServices& editor, SelectionProvider selected, std::function<void()> changed,
                                   std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FxSwitchControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Index"), 0,
      {.accessible_name = QStringLiteral("Switch Index"), .minimum = 0,
       .maximum = double(core::kMaximumFxSwitchIndex), .decimals = 0, .step = 1}, this);
  auto* index = wrapper->editor();
  index->setToolTip(attribute_tooltip(QStringLiteral("FxGraphSwitchIndex")));
  index->setObjectName(QStringLiteral("switch_index"));
  bindings_.leading(editor_, index, {.animatable = true, .addresses = [this] { return addresses(); }, .property = "switch_index"},
                    [this] { refresh(); changed_(); }, failed_, this);
  update_ = [index](const Entries& entries) {
    const auto first = entries.front().index;
    set_numeric_mixed(*index, std::ranges::any_of(entries, [&](const auto& t) { return t.index != first; }), double(first));
  };
  connect(index, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    stream(std::uint32_t(std::lround(std::clamp(value, 0.0, double(core::kMaximumFxSwitchIndex)))));
  });
  connect(index, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  index->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout->addWidget(wrapper);
}
FxSwitchControls::~FxSwitchControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool FxSwitchControls::gestureActive() const { return static_cast<bool>(gesture_); }
void FxSwitchControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::fx_switch;
  setVisible(active_);
  if (active_) refresh();
}
auto FxSwitchControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::fx_switch)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::fx_switch) result.push_back({t, found->switch_index});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> FxSwitchControls::addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, "switch_index")});
  return result;
}
bool FxSwitchControls::begin() {
  return gesture_.begin_effects("Edit Switch", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool FxSwitchControls::stream(std::uint32_t index) {
  core::EffectProperties properties;
  properties.switch_index = index;
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties)))
    return false;
  previewed_();
  return true;
}
void FxSwitchControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}
void FxSwitchControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  update_(entries);
  bindings_.refresh();
}
void FxSwitchControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
}  // namespace vecto::ui::windows
