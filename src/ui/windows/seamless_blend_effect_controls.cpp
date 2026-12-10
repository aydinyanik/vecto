#include "seamless_blend_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
namespace {
bool applies_to_all(const auto& entries, std::string_view property) {
  return std::ranges::all_of(entries, [&](const auto& t) { return core::seamless_blend_parameter_applies(t.settings, property); });
}
} // namespace
template <class T, std::size_t N>
void SeamlessBlendEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::SeamlessBlendSettings::* member, std::optional<T> core::SeamlessBlendPatch::* edit, const char* tip) {
  const std::string id = std::string("seamless_blend.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Seamless Blend ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo,member,id](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
    combo->parentWidget()->setVisible(applies_to_all(entries, id));
  });
  const auto submit = [this,edit](T value) { core::SeamlessBlendPatch patch; patch.*edit = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::SeamlessBlendSettings{}.*member, submit);
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  combo->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout_->addWidget(row);
}
SeamlessBlendEffectControls::SeamlessBlendEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("SeamlessBlendEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  add_choice("Mode", "mode", core::seamless_blend_mode_labels, &core::SeamlessBlendSettings::mode,
      &core::SeamlessBlendPatch::mode,
      "Match Colors keeps the artwork's detail and shifts its colors to blend into the artwork behind. "
      "Mix Textures also keeps the background's texture wherever it is stronger, for text or paint on a surface. "
      "Detail Only keeps the artwork's light and dark detail and takes every color from the background.");
  static constexpr std::array<const char*, 2> tips{
      "How much of the artwork's own detail survives the blend. 0% flattens it into the background; "
      "above 100% exaggerates it.",
      "How strongly the background's texture shows through the artwork. 0% ignores it, like Match Colors."};
  static_assert(tips.size() == core::kSeamlessBlendParameters.size());
  for (std::size_t i = 0; i < core::kSeamlessBlendParameters.size(); ++i) {
    const auto spec = core::kSeamlessBlendParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::SeamlessBlendSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Seamless Blend ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step, .suffix = QStringLiteral(" %")}, this);
    auto* field = wrapper->editor(); field->setToolTip(tips[i]); bind(field, id);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(applies_to_all(entries, spec.property));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Seamless Blend",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::SeamlessBlendPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.seamless_blend = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper);
  }
  hide();
}
SeamlessBlendEffectControls::~SeamlessBlendEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SeamlessBlendEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void SeamlessBlendEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::seamless_blend;
  setVisible(active_); if (active_) refresh();
}
auto SeamlessBlendEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::seamless_blend)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::seamless_blend) result.push_back({t, found->seamless_blend});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> SeamlessBlendEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void SeamlessBlendEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void SeamlessBlendEffectControls::apply_discrete(const core::SeamlessBlendPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Seamless Blend", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.seamless_blend = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void SeamlessBlendEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SeamlessBlendEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void SeamlessBlendEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
