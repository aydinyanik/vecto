#include "display_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "attribute_tooltips.hpp"
#include "attribute_help.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <map>

namespace vecto::ui::windows {
template <class T, std::size_t N>
void DisplayEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::DisplaySettings::* member, std::optional<T> core::DisplayPatch::* edit, const char* tip) {
  const std::string id = std::string("display.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Display ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo,member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this,edit](T value) { core::DisplayPatch patch; patch.*edit = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::DisplaySettings{}.*member, submit);
  auto* row = new QWidget(this); row->setObjectName(QString::fromStdString(id+".row"));
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  combo->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout_->addWidget(row);

}
DisplayEffectControls::DisplayEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("DisplayEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  auto* presets = new QComboBox(this);
  presets->setObjectName("DisplayPreset"); presets->setAccessibleName("Display Preset");
  presets->addItem("Apply Preset...");
  for (auto label : core::kDisplayPresetLabels) presets->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  bind_attribute_help(presets, "DisplayPreset"); layout_->addWidget(presets);
  connect(presets, qOverload<int>(&QComboBox::activated), this, [this,presets](int index) {
    { const QSignalBlocker blocker(presets); presets->setCurrentIndex(0); }
    if(index>0) apply_discrete(core::display_preset(static_cast<core::DisplayPreset>(index-1)));
  });
  add_choice("Pattern Space", "space", core::display_labels<core::DisplaySpace>, &core::DisplaySettings::space, &core::DisplayPatch::space,
      attribute_tooltip("effect.item.display.space").toUtf8().constData());
  add_choice("Image Sampling", "sampling", core::display_labels<core::DisplaySampling>, &core::DisplaySettings::sampling, &core::DisplayPatch::sampling,
      attribute_tooltip("effect.item.display.sampling").toUtf8().constData());
  add_choice("Layout", "layout", core::display_labels<core::DisplayLayout>, &core::DisplaySettings::layout, &core::DisplayPatch::layout,
      attribute_tooltip("effect.item.display.layout").toUtf8().constData());
  std::map<std::string,QWidget*> rows;
  for (std::size_t i = 0; i < core::kDisplayParameters.size(); ++i) {
    const auto spec = core::kDisplayParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::DisplaySettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Display ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = id == "display.aspect" || id == "display.phase" ? .01 : 1,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor();
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Display",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::DisplayPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.display = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper); rows.emplace(id,wrapper);
  }
  while (auto* item=layout_->takeAt(0)) delete item;
  layout_->addWidget(presets);
  layout_->addWidget(findChild<QWidget*>("display.space.row"));
  std::string_view section;
  for(const auto& spec : core::kDisplayParameters) {
    if(section!=spec.section) {
      section=spec.section;
      layout_->addWidget(new AttributeGroupTitle(QString::fromUtf8(section.data(), qsizetype(section.size())),this));
      if(section=="Cells") layout_->addWidget(findChild<QWidget*>("display.sampling.row"));
      if(section=="Subpixels") layout_->addWidget(findChild<QWidget*>("display.layout.row"));
    }
    layout_->addWidget(rows.at(std::string(spec.property)));
  }
  for(const auto& pair : {std::pair{"display.spacing","display.thickness"},
      std::pair{"display.scan_strength","display.softness"}, std::pair{"display.angle","display.phase"},
      std::pair{"display.cell_size","display.aspect"}, std::pair{"display.gap","display.rounding"},
      std::pair{"display.pitch","display.separation"}, std::pair{"display.brightness","display.contrast"},
      std::pair{"display.tint_hue","display.tint_saturation"}, std::pair{"display.band_position","display.band_width"},
      std::pair{"display.flicker","display.signal_rate"}, std::pair{"display.row_offset","display.row_dropout"}})
    pair_property_rows(layout_,rows.at(pair.first),rows.at(pair.second));
  auto* seed = ui::make_numeric_field("Seed", core::DisplaySettings{}.seed,
      {.accessible_name="Display Seed",.minimum=0,.maximum=65535,.decimals=0,.step=1},this);
  auto* field=seed->editor(); bind(field,"display.seed"); layout_->addWidget(seed);
  updates_.push_back([field](const Entries& entries) {
    const int first=entries.front().settings.seed;
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t){return t.settings.seed!=first;}),first);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value) {
    if(refreshing_ || !gesture_.begin_effects("Edit Display",[this]() -> const Entries& {return gesture_start_=targets();})) return;
    core::EffectProperties properties; properties.display.emplace(); properties.display->seed=static_cast<int>(value);
    if(gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),properties))) previewed_();
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this]{gesture_.commit();});
  field->setEditingCanceledCallback([this]{gesture_.cancel();});
  hide();
}
DisplayEffectControls::~DisplayEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool DisplayEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void DisplayEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::display;
  setVisible(active_); if (active_) refresh();
}
auto DisplayEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::display)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::display) result.push_back({t, found->display});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> DisplayEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void DisplayEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void DisplayEffectControls::apply_discrete(const core::DisplayPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Display", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.display = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void DisplayEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void DisplayEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void DisplayEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
