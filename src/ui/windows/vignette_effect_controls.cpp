#include "vignette_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/color_commands.hpp"
#include "property_layout.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
VignetteEffectControls::VignetteEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("VignetteEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Contour"), this));
  const auto add_choice = [&]<typename Value, std::size_t Count>(const char* property, QString caption_text,
      const std::array<std::string_view, Count>& labels, Value core::VignetteSettings::* member,
      std::optional<Value> core::VignettePatch::* patch_member, const char* tooltip) {
    auto* combo = new QComboBox(this); combo->setObjectName(property);
    combo->setAccessibleName(QStringLiteral("Vignette ") + caption_text); combo->setPlaceholderText(QString(QChar(0x2014)));
    for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
    combo->setToolTip(tooltip);
    const std::string id(property);
    bindings_.leading(editor_, combo, {.animatable = true, .addresses = [this,id] { return addresses(id); },
        .property = id}, [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([combo,member](const Entries& entries) {
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto apply = [this,patch_member,caption_text](Value value) {
      core::VignettePatch patch; patch.*patch_member = value;
      apply_choice(patch, (QStringLiteral("Edit Vignette ") + caption_text).toStdString());
    };
    connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [apply](int value) {
      if (value >= 0) apply(static_cast<Value>(value));
    });
    bind_property_default(combo, core::VignetteSettings{}.*member, apply);
    auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
    auto* caption = new QLabel(caption_text, row); caption->setBuddy(combo);
    row_layout->addWidget(caption); row_layout->addWidget(combo, 1); layout->addWidget(row); return row;
  };
  add_choice("vignette.source", QStringLiteral("Source"), core::vignette_source_labels,
      &core::VignetteSettings::source, &core::VignettePatch::source,
      "Use the input outline, its rectangular bounds, or a live external closed contour. FX layers default to the artboard.");
  auto* reference = make_object_reference_picker(editor_, this, "vignette.source_object", "External Contour",
      [this](std::optional<core::Uuid> value) { core::EffectProperties p; p.vignette_source.emplace(value); apply(p); });
  reference->setToolTip("Closed curve used in its transformed position. Moving, rotating or animating it changes the shading boundary.");
  bindings_.leading(editor_, reference, {.animatable = true, .addresses = [this] { return addresses("vignette.source_object"); },
      .property = "vignette.source_object"}, [this] { refresh(); changed_(); }, failed_, this);
  layout->addWidget(reference);
  updates_.push_back([reference](const Entries& entries) {
    const auto first = entries.front().source; reference->setReference(first);
    reference->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.source != first; }));
    reference->setVisible(std::ranges::any_of(entries, [](const auto& t) { return t.settings.source == core::VignetteSource::external; }));
  });
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Falloff"), this));
  auto* direction = add_choice("vignette.direction", QStringLiteral("Direction"), core::vignette_direction_labels,
      &core::VignetteSettings::direction, &core::VignettePatch::direction,
      "Places the transition inside, outside, or centered across the contour. Invert swaps the colored and clear sides.");
  auto* invert = new MixedStateCheckBox(QStringLiteral("Invert"), this, false);
  invert->setObjectName("vignette.invert"); invert->setAccessibleName("Vignette Invert");
  invert->setToolTip("Swaps the colored and clear sides without changing the transition's position or width.");
  bindings_.leading(editor_, invert, {.animatable = true, .addresses = [this] { return addresses("vignette.invert"); },
      .property = "vignette.invert"}, [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([invert](const Entries& entries) {
    const bool first = entries.front().settings.invert;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.invert != first; });
    const QSignalBlocker blocker(invert); invert->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set_invert = [this](bool value) { core::VignettePatch p; p.invert = value; apply_choice(p, "Invert Vignette"); };
  bind_property_default(invert, false, set_invert);
  connect(invert, &QCheckBox::clicked, this, set_invert);
  layout->addWidget(invert); pair_property_rows(layout, direction, invert);
  // Shared scrub rows keep lengths together and offset/bias together.
  std::vector<QWidget*> rows;
  for (std::size_t i = 0; i < core::kVignetteParameters.size(); ++i) {
    const auto spec = core::kVignetteParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::VignetteSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Vignette ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = spec.scrub_step, .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id)); field->setToolTip(QString::fromUtf8(spec.tooltip.data(), qsizetype(spec.tooltip.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Vignette",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::VignettePatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.vignette = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout->addWidget(wrapper); rows.push_back(wrapper);
  }
  pair_property_rows(layout, rows[0], rows[4]);
  pair_property_rows(layout, rows[1], rows[2]);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Color"), this));
  color_ = new CompactAppearanceColorControl("Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, core::VignetteSettings{}.color, true);
  color_->setObjectName("vignette.color"); color_->setStableSamplingSource(true);
  color_->setToolTip("Vignette color, black by default. Click to open the picker or drag to sample. Alpha controls tint strength; coverage stays unchanged.");
  color_->configureAnimation(editor_, [this] { return addresses("vignette.color"); }, [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("vignette.color")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
    if (gesture_.check(result)) previewed_();
  });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  updates_.push_back([this](const Entries& entries) {
    const auto first = entries.front().settings.color; color_->setColor(first);
    color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.color != first; }));
  });
  layout->addWidget(color_);
  hide();
}
VignetteEffectControls::~VignetteEffectControls() {
  destroying_ = true; color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool VignetteEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void VignetteEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::vignette;
  setVisible(active_); if (active_) refresh();
}
auto VignetteEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::vignette)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::vignette) result.push_back({t, found->vignette, found->vignette_source});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> VignetteEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
bool VignetteEffectControls::begin() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Vignette", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void VignetteEffectControls::apply_choice(const core::VignettePatch& patch, const std::string&) {
  core::EffectProperties p; p.vignette = patch; apply(p);
}
void VignetteEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (begin() && gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void VignetteEffectControls::preview_color(core::Color color, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> samples;
  for (const auto& t : targets()) {
    auto value = color; if (rgb_only) value.alpha = t.settings.color.alpha;
    samples.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "vignette.color"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(samples, "Edit Vignette Color"))) previewed_();
}
void VignetteEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void VignetteEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void VignetteEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
