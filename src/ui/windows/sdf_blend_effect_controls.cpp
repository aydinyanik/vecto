#include "sdf_blend_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
SdfBlendEffectControls::SdfBlendEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("SdfBlendEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  // Step-animated choices share one combo binding: Mode and Color Interpolation.
  const auto add_choice = [&]<typename Value, std::size_t Count>(const char* property, QString caption_text,
      const std::array<std::string_view, Count>& labels, Value core::SdfBlendSettings::* member,
      std::optional<Value> core::SdfBlendPatch::* patch_member, const char* tooltip) {
    auto* combo = new QComboBox(this); combo->setObjectName(property);
    combo->setAccessibleName(QStringLiteral("SDF Blend ") + caption_text); combo->setPlaceholderText(QString(QChar(0x2014)));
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
      core::SdfBlendPatch patch; patch.*patch_member = value;
      apply_choice(patch, (QStringLiteral("Edit SDF Blend ") + caption_text).toStdString());
    };
    connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [apply](int value) {
      if (value >= 0) apply(static_cast<Value>(value));
    });
    bind_property_default(combo, core::SdfBlendSettings{}.*member, apply);
    auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
    auto* caption = new QLabel(caption_text, row); caption->setBuddy(combo);
    row_layout->addWidget(caption); row_layout->addWidget(combo, 1); layout->addWidget(row);
  };
  add_choice("sdf_blend.mode", QStringLiteral("Mode"), core::sdf_blend_mode_labels, &core::SdfBlendSettings::mode,
      &core::SdfBlendPatch::mode, "Exact keeps a separate distance field per object and blends overlaps. "
      "Fast tags all objects in one image, so many objects stay fast; overlaps do not blend.");
  constexpr std::array tips{
      "How far apart objects start to merge, in local units (world units on an FX Layer). Supports spatial Fields.",
      "Smoothness of the merge. Zero joins objects with a hard union. Supports spatial Fields.",
      "How much object colors mix across the merge. Zero keeps each object's own color with a hard seam."};
  // Fusion (the shared FX page title): Mode, Distance and Blend Strength; Color: blend and its options.
  std::vector<QWidget*> rows;
  for (std::size_t i = 0; i < core::kSdfBlendParameters.size(); ++i) {
    const auto spec = core::kSdfBlendParameters[i];
    if (spec.property == "sdf_blend.color_blend") layout->addWidget(new AttributeGroupTitle(QStringLiteral("Color"), this));
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::SdfBlendSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("SDF Blend ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = spec.scrub_step, .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id)); field->setToolTip(tips[i]);
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit SDF Blend",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::SdfBlendPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.sdf_blend = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout->addWidget(wrapper); rows.push_back(wrapper);
  }
  pair_property_rows(layout, rows[0], rows[1]);
  add_choice("sdf_blend.color_space", QStringLiteral("Color Interpolation"), core::sdf_blend_color_space_labels,
      &core::SdfBlendSettings::color_space, &core::SdfBlendPatch::color_space,
      "Color space used to blend object colors. Pigment (default) mixes like paint, so blue and yellow "
      "make green. OKLCH and CIELCH turn the hue evenly "
      "along the shortest way around the color wheel, keeping colors vivid.");
  add_choice("sdf_blend.overlap", QStringLiteral("Overlap"), core::sdf_blend_overlap_labels,
      &core::SdfBlendSettings::overlap, &core::SdfBlendPatch::overlap,
      "How colors blend where objects overlap (Exact mode). Edge Depth blends inward from each edge over the "
      "Color Blend width. Full Overlap spreads the gradient across the whole overlap, whatever the Distance.");
  hide();
}
SdfBlendEffectControls::~SdfBlendEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SdfBlendEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void SdfBlendEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::sdf_blend;
  setVisible(active_); if (active_) refresh();
}
auto SdfBlendEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::sdf_blend)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::sdf_blend) result.push_back({t, found->sdf_blend});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> SdfBlendEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void SdfBlendEffectControls::apply_choice(const core::SdfBlendPatch& patch, const std::string& label) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects(label, [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.sdf_blend = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void SdfBlendEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SdfBlendEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void SdfBlendEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
