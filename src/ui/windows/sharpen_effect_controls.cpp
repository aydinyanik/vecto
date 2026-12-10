#include "sharpen_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <map>

namespace vecto::ui::windows {
namespace {
bool applies_to_all(const auto& entries, std::string_view property) {
  return std::ranges::all_of(entries, [&](const auto& t) { return core::sharpen_parameter_applies(t.settings, property); });
}
} // namespace
template <class T, std::size_t N>
void SharpenEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::SharpenSettings::* member, std::optional<T> core::SharpenPatch::* edit, const char* tip) {
  const std::string id = std::string("sharpen.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Sharpen ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo,member,id](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
    combo->parentWidget()->setVisible(applies_to_all(entries, id));
  });
  const auto submit = [this,edit](T value) { core::SharpenPatch patch; patch.*edit = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::SharpenSettings{}.*member, submit);
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  combo->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout_->addWidget(row);
}
SharpenEffectControls::SharpenEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("SharpenEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  add_choice("Mode", "mode", core::sharpen_mode_labels, &core::SharpenSettings::mode, &core::SharpenPatch::mode,
      "Unsharp Mask adds back the detail a Gaussian blur removes, skipping differences below Threshold. "
      "Smart Sharpen chooses the blur to undo and adds noise, halo and tonal controls. "
      "Richardson\u2013Lucy deconvolves that blur iteratively for the most faithful restoration.");
  constexpr std::array tips{
      "Strength of the restored detail. 100% adds the removed detail once.",
      "Size of the blur being undone, in local units: Gaussian sigma, lens disk radius or half the motion length. "
      "Supports spatial Fields.",
      "Tone difference, in 0-255 levels, below which pixels stay unsharpened. Protects smooth areas and noise.",
      "Direction of the motion blur being undone, in degrees.",
      "Richardson\u2013Lucy deconvolution steps. More steps restore finer detail and amplify more noise. "
      "Interactive edits use at most 10.",
      "Suppresses faint detail such as noise and grain while keeping strong edges sharp.",
      "Limits bright and dark halos by keeping sharpened tones within the surrounding tonal range.",
      "Reduces sharpening in dark tones.",
      "Reduces sharpening in bright tones.",
      "Tonal range that Shadow Fade and Highlight Fade affect, measured from black and from white."};
  static_assert(tips.size() == core::kSharpenParameters.size());
  std::map<std::string, QWidget*, std::less<>> rows;
  for (std::size_t i = 0; i < core::kSharpenParameters.size(); ++i) {
    const auto spec = core::kSharpenParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::SharpenSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Sharpen ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = id == "sharpen.radius" ? 2 : 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : id == "sharpen.angle" ? QString(QChar(0x00b0)) : QString{}}, this);
    auto* field = wrapper->editor(); field->setToolTip(tips[i]); bind(field, id);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(applies_to_all(entries, spec.property));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Sharpen",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::SharpenPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.sharpen = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    rows[id] = wrapper;
  }
  auto* luma = new MixedStateCheckBox("Luminance Only", this, core::SharpenSettings{}.luminance_only);
  luma->setAccessibleName("Sharpen Luminance Only");
  luma->setToolTip("Sharpens brightness only, so edges gain contrast without colored fringes. "
      "Off sharpens each color channel separately.");
  bind(luma, "sharpen.luminance_only");
  updates_.push_back([luma](const Entries& entries) {
    const bool first = entries.front().settings.luminance_only;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.luminance_only != first; });
    const QSignalBlocker blocker(luma); luma->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(luma, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    apply_discrete(core::SharpenPatch{.luminance_only = value == Qt::Checked});
  });
  // Sharpen (the shared page title), Detail, Mode Options, then folded Tonal Protection.
  auto* top = layout_;
  for (const auto* id : {"sharpen.amount", "sharpen.radius"}) top->addWidget(rows.at(id));
  pair_property_rows(top, rows.at("sharpen.amount"), rows.at("sharpen.radius"));
  top->addWidget(luma);
  auto* detail = new AttributeGroupTitle(QStringLiteral("Detail"), this); top->addWidget(detail);
  for (const auto* id : {"sharpen.threshold", "sharpen.reduce_noise", "sharpen.halo"}) top->addWidget(rows.at(id));
  auto* options = new AttributeGroupTitle(QStringLiteral("Mode Options"), this); top->addWidget(options);
  add_choice("Remove", "remove", core::sharpen_remove_labels, &core::SharpenSettings::remove, &core::SharpenPatch::remove,
      "The blur to undo: Gaussian for general softness, Lens for out-of-focus disks, "
      "Motion for a straight blur along Angle.");
  for (const auto* id : {"sharpen.angle", "sharpen.iterations"}) top->addWidget(rows.at(id));
  auto* tonal = new CollapsibleAttributeSection(QStringLiteral("Tonal Protection"), [&](QWidget* parent) {
    auto* body = new QWidget(parent); auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0,0,0,0); column->setSpacing(5);
    for (const auto* id : {"sharpen.shadow_fade", "sharpen.highlight_fade", "sharpen.tonal_width"}) column->addWidget(rows.at(id));
    return body;
  }, this);
  tonal->setDefaultExpanded(false); top->addWidget(tonal);
  // A group shows while any of its rows applies to every selected Sharpen.
  updates_.push_back([detail, options, tonal](const Entries& entries) {
    const auto any = [&](std::initializer_list<std::string_view> ids) {
      return std::ranges::any_of(ids, [&](std::string_view id) { return applies_to_all(entries, id); });
    };
    detail->setVisible(any({"sharpen.threshold", "sharpen.reduce_noise", "sharpen.halo"}));
    options->setVisible(any({"sharpen.remove", "sharpen.angle", "sharpen.iterations"}));
    tonal->setVisible(any({"sharpen.shadow_fade", "sharpen.highlight_fade", "sharpen.tonal_width"}));
  });
  hide();
}
SharpenEffectControls::~SharpenEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SharpenEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void SharpenEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::sharpen;
  setVisible(active_); if (active_) refresh();
}
auto SharpenEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::sharpen)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::sharpen) result.push_back({t, found->sharpen});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> SharpenEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void SharpenEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void SharpenEffectControls::apply_discrete(const core::SharpenPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Sharpen", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.sharpen = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void SharpenEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SharpenEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void SharpenEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
