#include "fx_group_repeat_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <cmath>

namespace vecto::ui::windows {
FxGroupRepeatControls::FxGroupRepeatControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FxGroupRepeatControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  title_ = new AttributeGroupTitle(QStringLiteral("Repeat"), this);
  layout_->addWidget(title_);
  const core::RepeatIntent defaults{.iterations = 1, .output = core::RepeatOutput::last};
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Iterations"), defaults.iterations,
      {.accessible_name = QStringLiteral("FX Group Iterations"), .minimum = 1,
       .maximum = double(core::kMaximumRepeatIterations), .decimals = 0, .step = 1}, this);
  auto* iterations = wrapper->editor();
  iterations->setToolTip("How many times this group's FX run, as one pass each. One runs them once. Steps inside "
      "the group take turns per pass. Use an Index Field set to Counts: Repeat Iteration to vary a parameter per pass.");
  bind(iterations, "iterations");
  iterations_ = iterations;
  tips_.push_back({iterations, {iterations->toolTip(), QStringLiteral("FxGraphRepeatIterations")}});
  updates_.push_back([iterations](const Entries& entries) {
    const auto first = entries.front().settings.iterations;
    set_numeric_mixed(*iterations, std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.iterations != first; }), double(first));
  });
  connect(iterations, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    stream({.iterations = std::uint32_t(std::lround(std::clamp(value, 1.0, double(core::kMaximumRepeatIterations))))});
  });
  connect(iterations, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  iterations->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);

  auto* mode = choice("Each Pass Starts From", "mode", {QStringLiteral("From Source"), QStringLiteral("Accumulate")},
      "From Source runs every pass on the group's input, so passes differ only through Steps or Fields counting "
      "Repeat Iteration. Accumulate runs each pass on the previous pass's result.");
  updates_.push_back([mode](const Entries& entries) {
    const auto first = entries.front().settings.mode;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.mode != first; });
    const QSignalBlocker blocker(mode); mode->setProperty("vectoMixed", mixed); mode->setCurrentIndex(mixed ? -1 : int(first));
  });
  mode_row_ = mode->parentWidget();
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (!refreshing_ && value >= 0) apply({.mode = static_cast<core::RepeatMode>(value)});
  });
  bind_property_default(mode, defaults.mode, [this](core::RepeatMode value) { apply({.mode = value}); });

  auto* output = choice("Keep", "output", {QStringLiteral("All Passes"), QStringLiteral("Last Only")},
      "All Passes layers the result of every pass. Last Only keeps the final pass.");
  updates_.push_back([output](const Entries& entries) {
    const auto first = entries.front().settings.output;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.output != first; });
    const QSignalBlocker blocker(output); output->setProperty("vectoMixed", mixed); output->setCurrentIndex(mixed ? -1 : int(first));
  });
  tips_.push_back({output, {output->toolTip(), QStringLiteral("FxGraphRepeatKeep")}});
  connect(output, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (!refreshing_ && value >= 0) apply({.output = static_cast<core::RepeatOutput>(value)});
  });
  bind_property_default(output, defaults.output, [this](core::RepeatOutput value) { apply({.output = value}); });

  auto* order = choice("Draw Order", "draw_order", {QStringLiteral("Last Behind"), QStringLiteral("Last on Top")},
      "Last Behind layers later passes below earlier ones, so growing results stay visible as bands. "
      "Last on Top layers them above.");
  keep_all_rows_.push_back(order->parentWidget());
  tips_.push_back({order, {order->toolTip(), QStringLiteral("FxGraphRepeatDrawOrder")}});
  updates_.push_back([order](const Entries& entries) {
    const auto first = entries.front().settings.draw_order;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.draw_order != first; });
    const QSignalBlocker blocker(order); order->setProperty("vectoMixed", mixed); order->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(order, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (!refreshing_ && value >= 0) apply({.draw_order = static_cast<core::RepeatDrawOrder>(value)});
  });
  bind_property_default(order, defaults.draw_order, [this](core::RepeatDrawOrder value) { apply({.draw_order = value}); });

  auto* source = new MixedStateCheckBox("Include Source", this, defaults.include_source);
  source->setAccessibleName("FX Group Include Source");
  source->setToolTip("Also layer the group's unprocessed input, as the pass before the first.");
  bind(source, "include_source");
  keep_all_rows_.push_back(source);
  tips_.push_back({source, {source->toolTip(), QStringLiteral("FxGraphRepeatIncludeSource")}});
  updates_.push_back([source](const Entries& entries) {
    const bool first = entries.front().settings.include_source;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.include_source != first; });
    const QSignalBlocker blocker(source); source->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(source, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (!refreshing_ && value != Qt::PartiallyChecked) apply({.include_source = value == Qt::Checked});
  });
  layout_->addWidget(source);
  hide();
}
FxGroupRepeatControls::~FxGroupRepeatControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool FxGroupRepeatControls::gestureActive() const { return static_cast<bool>(gesture_); }
void FxGroupRepeatControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && (effect->type == core::EffectType::group || effect->type == core::EffectType::fx_repeat);
  setVisible(active_);
  if (!active_) return;
  if (kind_ != effect->type) {
    kind_ = effect->type;
    const bool zone = kind_ == core::EffectType::fx_repeat;
    mode_row_->setVisible(!zone);
    // A Repeat End's FX card already carries the Repeat heading.
    title_->setVisible(!zone);
    for (const auto& [widget, tip] : tips_) widget->setToolTip(zone ? attribute_tooltip(tip.second) : tip.first);
    iterations_->setDefaultValue(zone ? 4.0 : 1.0);
  }
  refresh();
}
auto FxGroupRepeatControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(kind_)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == kind_) result.push_back({t, found->repeat});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> FxGroupRepeatControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void FxGroupRepeatControls::bind(QWidget* field, const char* name) {
  const auto id = std::string("repeat.") + name;
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
QComboBox* FxGroupRepeatControls::choice(const char* label, const char* name, QStringList items, const char* tip) {
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0); row_layout->setSpacing(5);
  auto* combo = new QComboBox(row);
  combo->addItems(items);
  combo->setAccessibleName(QStringLiteral("FX Group ") + label);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  combo->setToolTip(tip);
  bind(combo, name);
  auto* caption = new QLabel(label, row);
  caption->setBuddy(combo);
  row_layout->addWidget(caption); row_layout->addWidget(combo, 1);
  layout_->addWidget(row);
  return combo;
}
bool FxGroupRepeatControls::begin() {
  return gesture_.begin_effects(kind_ == core::EffectType::fx_repeat ? "Edit Repeat" : "Edit FX Group Repeat", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool FxGroupRepeatControls::stream(const core::RepeatPatch& patch) {
  core::EffectProperties properties; properties.repeat = patch;
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties)))
    return false;
  previewed_();
  return true;
}
void FxGroupRepeatControls::apply(const core::RepeatPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(patch)) gesture_.commit();
}
void FxGroupRepeatControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void FxGroupRepeatControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  const bool keep_all = std::ranges::any_of(entries, [](const auto& t) { return t.settings.output == core::RepeatOutput::all; });
  for (auto* row : keep_all_rows_) row->setVisible(keep_all);
  bindings_.refresh();
}
void FxGroupRepeatControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
