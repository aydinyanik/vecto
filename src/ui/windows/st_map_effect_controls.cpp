#include "st_map_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "fx_source_picker.hpp"
#include "property_reset.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtCore/QSignalBlocker>
#include "attribute_tooltips.hpp"
#include "attribute_help.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {
StMapEffectControls::StMapEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("StMapEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  const auto row = [this](const QString& label, QWidget* field) {
    auto* wrapper = new QWidget(this); auto* layout = new QHBoxLayout(wrapper);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    auto* caption = new QLabel(label,wrapper); caption->setBuddy(field);
    layout->addWidget(caption); layout->addWidget(field,1); layout_->addWidget(wrapper);
  };
  auto* source = make_fx_source_picker(editor_,this,"st_map.source_object","UV Image / Video / FX Branch",
      &core::EffectProperties::st_map_source,[this](const auto& p) { apply(p); });
  bind(source,"st_map.source_object"); row("UV Source",source);
  updates_.push_back([source](const Entries& entries) {
    const auto first = entries.front().source;
    source->setReference(first);
    source->setMixed(std::ranges::any_of(entries,[&](const auto& t) { return t.source != first; }));
  });
  const auto combo = [this,&row]<class T>(const char* label, const char* property,
      T core::StMapSettings::* member, std::optional<T> core::StMapPatch::* patch, const auto& labels) {
    auto* field = new QComboBox(this); field->setAccessibleName(label);
    for (const auto text : labels) field->addItem(QString::fromUtf8(text.data(),qsizetype(text.size())));
    field->setPlaceholderText(QString(QChar(0x2014))); bind(field,property);
    updates_.push_back([field,member](const Entries& entries) {
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker block(field); field->setProperty("vectoMixed",mixed); field->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto edit = [this,patch](T value) { core::EffectProperties p; p.st_map.emplace().*patch = value; apply(p); };
    bind_property_default(field,core::StMapSettings{}.*member,edit);
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int i) {
      if (!refreshing_ && i >= 0) edit(static_cast<T>(i));
    });
    row(label,field);
  };
  combo("U Channel","st_map.u_channel",&core::StMapSettings::u_channel,&core::StMapPatch::u_channel,core::st_map_channel_labels);
  combo("V Channel","st_map.v_channel",&core::StMapSettings::v_channel,&core::StMapPatch::v_channel,core::st_map_channel_labels);
  constexpr std::array<std::string_view,4> edges{"Transparent","Clamp","Repeat","Mirror"};
  combo("Image Edges","st_map.edge",&core::StMapSettings::edge,&core::StMapPatch::edge,edges);
  auto* flip = new MixedStateCheckBox("Flip V",this,core::StMapSettings{}.flip_v);
  flip->setAccessibleName("Flip V"); bind(flip,"st_map.flip_v"); layout_->addWidget(flip);
  updates_.push_back([flip](const Entries& entries) {
    const bool first = entries.front().settings.flip_v;
    const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.settings.flip_v != first; });
    const QSignalBlocker block(flip); flip->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(flip,&QCheckBox::clicked,this,[this](bool value) {
    if (!refreshing_) { core::EffectProperties p; p.st_map.emplace().flip_v = value; apply(p); }
  });
  QWidget* pair = nullptr;
  for (std::size_t i = 0; i < core::kStMapParameters.size(); ++i) {
    const auto spec = core::kStMapParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::StMapSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("ST Map ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor();
    if (!spec.field) field->setSpecialValueText("Auto");
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit ST Map",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::StMapPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.st_map = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    if (i == 1 || i == 4 || i == 6) {
      pair = new QWidget(this); auto* layout = new QHBoxLayout(pair);
      layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->addWidget(wrapper,1); layout_->addWidget(pair);
    } else if (i == 2 || i == 5 || i == 7) {
      static_cast<QHBoxLayout*>(pair->layout())->addWidget(wrapper,1);
    } else layout_->addWidget(wrapper);
  }
  hide();
}
StMapEffectControls::~StMapEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool StMapEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void StMapEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::st_map;
  setVisible(active_); if (active_) refresh();
}
auto StMapEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::st_map)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::st_map) result.push_back({t, found->st_map, found->st_map_source});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> StMapEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void StMapEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
  bind_attribute_help(field,QStringLiteral("effect.item.") + QString::fromStdString(property));
}
void StMapEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit ST Map",[this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),properties))) gesture_.commit();
}
void StMapEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void StMapEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void StMapEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
