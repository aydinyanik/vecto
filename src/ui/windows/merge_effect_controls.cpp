#include "merge_effect_controls.hpp"

#include "attribute_group_header.hpp"
#include "vecto/core/effect_commands.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {

MergeEffectControls::MergeEffectControls(core::EditorServices& editor, SelectionProvider selected,
                                         std::function<void()> changed, std::function<void()> previewed,
                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      selected_(std::move(selected)),
      changed_(std::move(changed)),
      previewed_(std::move(previewed)),
      failed_(std::move(failed)) {
  setObjectName("MergeEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  apply_mode_and_blend();

  // Operator: Porter-Duff style compositing, used with the Normal blend mode.
  auto* operation = new QComboBox(this);
  operation->addItems({"Over", "In", "Held Out", "Atop", "XOr", "Under", "Mask", "Stencil"});
  operation->setObjectName("merge.operation");
  operation->setAccessibleName("Operator");
  operation->setPlaceholderText(QString(QChar(0x2014)));
  bind(operation, "merge.operation");
  updates_.push_back([operation](const Entries& entries) {
    const auto value = entries.front().entry.merge.operation;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.merge.operation != value; });
    const QSignalBlocker blocker(operation);
    operation->setProperty("vectoMixed", mixed);
    operation->setCurrentIndex(mixed ? -1 : int(value));
  });
  const auto set_operation = [this](core::MergeOperator value) {
    P p;
    p.operation = value;
    apply({.merge = p});
  };
  connect(operation, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, set_operation](int value) {
    if (!refreshing_ && value >= 0) set_operation(static_cast<core::MergeOperator>(value));
  });
  bind_property_default(operation, S{}.operation, set_operation);
  operator_row_ = row("Operator", operation);

  number("Subtractive – Additive", "subtractive_additive", &S::subtractive_additive, &P::subtractive_additive, 0, 1, 100);
  additive_ = layout_->itemAt(layout_->count() - 1)->widget();
  number("Alpha Gain", "alpha_gain", &S::alpha_gain, &P::alpha_gain, 0, 1, 100);
  number("Burn In", "burn_in", &S::burn_in, &P::burn_in, 0, 1, 100);
  burn_in_ = layout_->itemAt(layout_->count() - 1)->widget();
  number("Gain", "gain", &S::gain, &P::gain, 0, 10, 1);

  layout_->addWidget(new AttributeGroupTitle("Channels", this));
  auto* channels = new QHBoxLayout;
  channels->setContentsMargins(0, 0, 0, 0);
  layout_->addLayout(channels);
  toggle(*channels, "Red", "red", &S::red, &P::red);
  toggle(*channels, "Green", "green", &S::green, &P::green);
  toggle(*channels, "Blue", "blue", &S::blue, &P::blue);
  toggle(*channels, "Alpha", "alpha", &S::alpha, &P::alpha);
  channels->addStretch(1);
  layout_->addWidget(new AttributeGroupTitle("Front Transform", this));
  hide();
}

MergeEffectControls::~MergeEffectControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool MergeEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void MergeEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::merge;
  setVisible(active_);
  if (active_) refresh();
}

auto MergeEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::merge)) {
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found = std::ranges::find(*effects, target.effect, &core::EffectEntry::id);
    if (found != effects->end() && found->type == core::EffectType::merge) result.push_back({target, *found});
  }
  return result;
}

void MergeEffectControls::bind(QWidget* field, std::string name, std::string help) {
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets())
      result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
    return result;
  }, .property = std::move(help)}, [this] { refresh(); changed_(); }, failed_, this);
}

QWidget* MergeEffectControls::row(const char* label, QWidget* field) {
  auto* wrapper = new QWidget(this);
  auto* layout = new QHBoxLayout(wrapper);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* caption = new QLabel(label, wrapper);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  layout_->addWidget(wrapper);
  return wrapper;
}

// Apply Mode is the shared blend mode menu and Blend the FX opacity, as on other FX's
// Compositing tab.
void MergeEffectControls::apply_mode_and_blend() {
  auto* mode = new BlendModeButton(this);
  mode->setObjectName("FxGraphMergeApplyMode");
  mode->setAccessibleName("Apply Mode");
  mode->setAllowPassThrough(false);
  mode->setDefaultValue(core::default_effect_blend_mode(core::EffectType::merge));
  mode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  bind(mode, "blend_mode", "FxGraphMergeApplyMode");
  const auto set_mode = [](core::BlendMode value) {
    core::EffectProperties properties;
    properties.blend_mode = value;
    return properties;
  };
  mode->setCallbacks(
      [this, set_mode](core::BlendMode value) {
        if (!refreshing_) stream(set_mode(value));
      },
      [this] { gesture_.cancel(); },
      [this, set_mode](core::BlendMode value) {
        if (gesture_) gesture_.commit();
        else apply(set_mode(value));
      });
  updates_.push_back([mode](const Entries& entries) {
    const auto value = entries.front().entry.blend_mode;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.blend_mode != value; });
    mode->setMode(value, mixed);
  });
  row("Apply Mode", mode);

  auto* wrapper = ui::make_numeric_field("Blend", 100, {.object_name = QStringLiteral("FxGraphMergeBlend"), .minimum = 0,
                                                         .maximum = 100}, this);
  auto* blend = wrapper->editor();
  blend->setSuffix("%");
  bind(blend, "opacity", "FxGraphMergeBlend");
  layout_->addWidget(wrapper);
  updates_.push_back([blend](const Entries& entries) {
    const auto value = entries.front().entry.opacity;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.opacity != value; });
    set_numeric_mixed(*blend, mixed, value * 100);
  });
  connect(blend, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    core::EffectProperties properties;
    properties.opacity = value / 100;
    stream(properties);
  });
  connect(blend, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  blend->setEditingCanceledCallback([this] { gesture_.cancel(); });
}

void MergeEffectControls::number(const char* label, const char* name, double S::* member,
                                 std::optional<double> P::* edit, double low, double high, double factor) {
  auto* wrapper = ui::make_numeric_field(label, (S{}.*member) * factor,
      {.object_name = QStringLiteral("merge.") + name, .minimum = low * factor, .maximum = high * factor}, this);
  auto* field = wrapper->editor();
  if (factor == 100) field->setSuffix("%");
  bind(field, std::string("merge.") + name);
  layout_->addWidget(wrapper);
  updates_.push_back([field, member, factor](const Entries& entries) {
    const auto value = entries.front().entry.merge.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.merge.*member != value; });
    set_numeric_mixed(*field, mixed, value * factor);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit, factor](double value) {
    if (refreshing_) return;
    P p;
    p.*edit = value / factor;
    stream({.merge = p});
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
}

void MergeEffectControls::toggle(QLayout& layout, const char* label, const char* name, bool S::* member,
                                 std::optional<bool> P::* edit) {
  auto* box = new MixedStateCheckBox(label, this, false);
  box->setObjectName(QStringLiteral("merge.") + name);
  bind(box, std::string("merge.") + name);
  layout.addWidget(box);
  updates_.push_back([box, member](const Entries& entries) {
    const auto value = entries.front().entry.merge.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.merge.*member != value; });
    const QSignalBlocker blocker(box);
    box->setCheckState(mixed ? Qt::PartiallyChecked : value ? Qt::Checked : Qt::Unchecked);
  });
  const auto set = [this, edit](bool value) {
    P p;
    p.*edit = value;
    apply({.merge = p});
  };
  connect(box, &QCheckBox::checkStateChanged, this, [this, set](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) set(state == Qt::Checked);
  });
  bind_property_default(box, S{}.*member, set);
}

bool MergeEffectControls::begin() { return gesture_.begin_effects("Edit Merge", [this] { return targets(); }); }

void MergeEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.submit_effects(p)) return;
  previewed_();
}

void MergeEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  gesture_.commit();
  stream(p);
  gesture_.commit();
}

void MergeEffectControls::finish(const core::ActionResult& result) {
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void MergeEffectControls::refresh_values() {
  if (gesture_) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  // Operator, Subtractive - Additive and Burn In apply with the Normal blend mode only.
  const bool normal = std::ranges::all_of(entries, [](const auto& t) {
    return t.entry.blend_mode == core::BlendMode::normal;
  });
  operator_row_->setEnabled(normal);
  additive_->setEnabled(normal);
  burn_in_->setEnabled(normal);
  bindings_.refresh();
}

void MergeEffectControls::refresh() {
  if (!active_ || gesture_) return;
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
