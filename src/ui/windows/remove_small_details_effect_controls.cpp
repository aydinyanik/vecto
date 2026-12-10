#include "remove_small_details_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <map>

namespace vecto::ui::windows {
RemoveSmallDetailsEffectControls::RemoveSmallDetailsEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("RemoveSmallDetailsEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  const auto combo = [this,layout]<class T, std::size_t N>(const char* label, const char* property,
      const std::array<std::string_view, N>& labels, T core::RemoveSmallDetailsSettings::* member,
      std::optional<T> core::RemoveSmallDetailsPatch::* patch) {
    auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
    auto* field = new QComboBox(row); field->setObjectName(property);
    field->setAccessibleName(QStringLiteral("Remove Small Details ") + label);
    field->setPlaceholderText(QString(QChar(0x2014)));
    for (const auto text : labels) field->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
        .property = property}, [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([field,row,member,property](const Entries& entries) {
      row->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::remove_small_details_parameter_applies(t.settings, property);
      }));
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed", mixed);
      field->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto edit = [this,patch](T value) { core::RemoveSmallDetailsPatch p; p.*patch = value; apply(p, true); };
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [edit](int value) { if (value >= 0) edit(static_cast<T>(value)); });
    bind_property_default(field, core::RemoveSmallDetailsSettings{}.*member, edit);
    auto* caption = new QLabel(label, row); caption->setBuddy(field);
    row_layout->addWidget(caption); row_layout->addWidget(field, 1); layout->addWidget(row);
  };
  combo("Mode", "remove_small_details.mode", core::remove_small_details_mode_labels,
      &core::RemoveSmallDetailsSettings::mode, &core::RemoveSmallDetailsPatch::mode);
  std::map<std::string, QWidget*, std::less<>> rows;
  for (const auto spec : core::kRemoveSmallDetailsParameters) {
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::RemoveSmallDetailsSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Remove Small Details ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = spec.scrub_step, .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id));
    field->setToolTip(QString::fromUtf8(spec.tooltip.data(), qsizetype(spec.tooltip.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::remove_small_details_parameter_applies(t.settings, spec.property);
      }));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      core::RemoveSmallDetailsPatch patch; patch.*spec.patch = value / spec.display_scale; apply(patch, false);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); }); rows[id] = wrapper;
  }
  combo("Mask Target", "remove_small_details.target", core::remove_small_details_target_labels,
      &core::RemoveSmallDetailsSettings::target, &core::RemoveSmallDetailsPatch::target);
  combo("Color Selection", "remove_small_details.selection", core::remove_small_details_selection_labels,
      &core::RemoveSmallDetailsSettings::selection, &core::RemoveSmallDetailsPatch::selection);
  for (const auto& spec : core::kRemoveSmallDetailsParameters) layout->addWidget(rows.at(std::string(spec.property)));
  color_ = new CompactAppearanceColorControl("Target Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this,
      core::RemoveSmallDetailsSettings{}.target_color, true);
  color_->setObjectName("remove_small_details.target_color"); color_->setStableSamplingSource(true);
  color_->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> result;
    for (const auto& t : targets()) result.push_back(t.selection);
    return result;
  });
  color_->configureAnimation(editor_, [this] { return addresses("remove_small_details.target_color"); },
      [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("remove_small_details.target_color")); },
      [this] {
        const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
        if (gesture_.check(result)) { refresh_color(); previewed_(); }
      });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  layout->addWidget(color_);
  hide();
}
RemoveSmallDetailsEffectControls::~RemoveSmallDetailsEffectControls() {
  destroying_ = true; color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool RemoveSmallDetailsEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void RemoveSmallDetailsEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) { gesture_.release(); color_->cancelEditing(); }
  if (gestureActive()) return;
  active_ = effect && effect->type == core::EffectType::remove_small_details;
  setVisible(active_); if (active_) refresh();
}
auto RemoveSmallDetailsEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::remove_small_details)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::remove_small_details) result.push_back({t, found->remove_small_details});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> RemoveSmallDetailsEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
bool RemoveSmallDetailsEffectControls::begin() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Remove Small Details", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void RemoveSmallDetailsEffectControls::apply(core::RemoveSmallDetailsPatch patch, bool commit) {
  if (refreshing_) return;
  if (commit && gesture_) gesture_.commit();
  if (!begin()) return;
  core::EffectProperties properties; properties.remove_small_details = patch;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return;
  if (commit) gesture_.commit(); else previewed_();
}
void RemoveSmallDetailsEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.target_color.alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect,
        "remove_small_details.target_color"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(values, "Edit Remove Small Details Target Color"))) {
    refresh_color(); previewed_();
  }
}
void RemoveSmallDetailsEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void RemoveSmallDetailsEffectControls::refresh_color() {
  const auto entries = targets(); if (entries.empty()) return;
  color_->setVisible(std::ranges::all_of(entries, [](const auto& t) {
    return core::remove_small_details_parameter_applies(t.settings, "remove_small_details.target_color");
  }));
  const auto first = entries.front().settings.target_color; color_->setColor(first);
  color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.target_color != first; }));
}
void RemoveSmallDetailsEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  refresh_color(); bindings_.refresh();
}
void RemoveSmallDetailsEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
